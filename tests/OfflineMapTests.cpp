// 离线地图的完整流程：真正启动 p1-map-publish / p1-map-server 两个程序，在桌面窗口里下载地图，
// 关闭服务端后看图、搜索、规划、导航到达，并在重启程序后继续使用。
#include "app/MainWindow.h"
#include "app/NavigationWorkflow.h"
#include "app/user/OfflinePage.h"
#include "app/user/UserDataService.h"
#include "app/voice/VoicePlaces.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include "pal/linux/storage/AsyncStorageService.h"
#include "ui/common/Dialogs.h"
#include "ui/common/Theme.h"
#include "ui/map/SimulatedDrive.h"

#include <QLocale>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace p1;

namespace {
constexpr char kToken[] = "offline-test-token-0123456789-abcdefgh";

// 两条东西向道路由三条短路连接，约 960 米；extra 用来产生内容不同的新版本。
QByteArray cityOsm(const QByteArray& extra = {}) {
    QByteArray xml = "<osm version=\"0.6\">";
    for (int row = 0; row < 2; ++row)
        for (int i = 0; i <= 10; ++i)
            xml += QStringLiteral("<node id=\"%1\" lat=\"%2\" lon=\"%3\"/>").arg(1 + row * 100 + i).arg(30.593 + row * 0.002, 0, 'f', 6).arg(114.300 + i * 0.001, 0, 'f', 6).toUtf8();
    xml += R"(<node id="500" lat="30.5931" lon="114.3098"><tag k="amenity" v="parking"/><tag k="name" v="东头停车场"/></node>)";
    xml += extra;
    for (int row = 0; row < 2; ++row) {
        xml += "<way id=\"" + QByteArray::number(10 + row) + "\">";
        for (int i = 0; i <= 10; ++i) xml += "<nd ref=\"" + QByteArray::number(1 + row * 100 + i) + "\"/>";
        xml += "<tag k=\"highway\" v=\"residential\"/><tag k=\"name\" v=\"" + QByteArray(row ? "北路" : "南路") + "\"/></way>";
    }
    for (int i : {0, 5, 10}) {
        const QByteArray a = QByteArray::number(1 + i), b = QByteArray::number(101 + i);
        xml += "<way id=\"" + QByteArray::number(20 + i) + "\"><nd ref=\"" + a + "\"/><nd ref=\"" + b + "\"/><tag k=\"highway\" v=\"residential\"/></way>";
    }
    return xml + "</osm>";
}
}  // namespace

class OfflineMapTests : public QObject {
    Q_OBJECT
private:
    std::unique_ptr<QTemporaryDir> dir_;
    std::unique_ptr<QProcess> server_;
    quint16 port_ = 0;

    bool publish(const QString& version, const QByteArray& osm) {
        QFile f(dir_->filePath("city.osm"));
        if (!f.open(QIODevice::WriteOnly) || f.write(osm) != osm.size()) return false;
        f.close();
        const auto imported = data::OsmImportParser(dir_->filePath("server-imports")).parse(f.fileName(), {}, {}, {});
        QProcess tool;
        tool.start(QStringLiteral(P1_MAP_PUBLISH), {"--data-dir", dir_->filePath("data"), "--source", imported.cachePath, "--id", "city", "--name", "测试城", "--dataset-version", version});
        const bool ok = tool.waitForFinished(20000) && tool.exitCode() == 0;
        if (!ok) qWarning() << tool.readAllStandardError();
        return ok;
    }
    bool startServer() {
        server_ = std::make_unique<QProcess>();
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert("P1_SERVER_TOKEN", kToken);
        environment.remove("DISPLAY");
        environment.remove("WAYLAND_DISPLAY");
        environment.remove("QT_QPA_PLATFORM");
        server_->setProcessEnvironment(environment);
        server_->start(QStringLiteral(P1_MAP_SERVER), {"--port", QString::number(port_), "--data-dir", dir_->filePath("data")});
        if (!server_->waitForReadyRead(15000)) { qWarning() << server_->readAllStandardError(); return false; }
        const auto match = QRegularExpression(":(\\d+)/api/v1").match(QString::fromUtf8(server_->readAllStandardOutput()));
        port_ = match.captured(1).toUShort();
        return port_ > 0;
    }
    bool stopServer() {
        server_->terminate();
        const bool ok = server_->waitForFinished(5000) && server_->exitStatus() == QProcess::NormalExit && server_->exitCode() == 0;
        QTcpSocket probe;
        probe.connectToHost(QHostAddress::LocalHost, port_);
        return ok && !probe.waitForConnected(500);
    }
    QString address() const { return QStringLiteral("http://127.0.0.1:%1").arg(port_); }

    struct Window {
        ui::Theme theme;
        app::MainWindow window;
        app::OfflinePage* page;
        QListWidget *maps, *offers;
        QLabel *source, *stage;
        explicit Window(const QString& imports) : window(theme, nullptr, imports), page(window.findChild<app::OfflinePage*>("offlinePage")),
            maps(page->findChild<QListWidget*>("offlinePackageList")), offers(page->findChild<QListWidget*>("offlineCandidateList")),
            source(page->findChild<QLabel*>("offlineSourceLabel")), stage(page->findChild<QLabel*>("offlineStage")) {
            theme.apply(*qApp);
            window.show();
            window.setCurrentPage("offline");
        }
        void click(const char* name) { page->findChild<QPushButton*>(name)->click(); }
        bool enabled(const char* name) { return page->findChild<QPushButton*>(name)->isEnabled(); }
        bool selectMap(const QString& id) {
            for (int i = 0; i < maps->count(); ++i) if (maps->item(i)->data(Qt::UserRole).toString() == id) { maps->setCurrentRow(i); return true; }
            return false;
        }
        void connectTo(const QString& address, const QString& token) {
            page->findChild<QLineEdit*>("offlineSourceInput")->setText(address);
            page->findChild<QLineEdit*>("offlineToken")->setText(token);
            click("offlineCheckUpdates");
        }
    };
    static bool download(Window& w, const QString& address) {
        w.connectTo(address, kToken);
        if (!QTest::qWaitFor([&] { return !w.page->busy(); }, 10000) || w.offers->count() != 1) { qWarning() << w.source->text(); return false; }
        w.offers->setCurrentRow(0);
        QSignalSpy finished(w.page, &app::OfflinePage::taskCompleted);
        w.click("offlineUpdate");
        const bool ok = QTest::qWaitFor([&] { return finished.count() == 1 && !w.page->busy(); }, 20000) && finished[0][1].toBool();
        if (!ok) qWarning() << w.stage->text();
        return ok;
    }

private slots:
    void init() {
        dir_ = std::make_unique<QTemporaryDir>();
        qputenv("P1_STORAGE_DATA_DIR", dir_->filePath("client").toUtf8());
        qputenv("XDG_CACHE_HOME", dir_->filePath("cache").toUtf8());  // 下载与瓦片缓存也隔离
        qunsetenv("P1_SERVER_TOKEN");
        port_ = 0;
    }
    void cleanup() {
        if (server_ && server_->state() != QProcess::NotRunning) { server_->terminate(); server_->waitForFinished(5000); }
        server_.reset();
        dir_.reset();
    }

    void downloadThenUseWithoutServer() {
        QVERIFY(publish("2026.12.24", cityOsm()));
        QVERIFY(startServer());
        const QString imports = dir_->filePath("empty-imports");
        {
            Window w(imports);
            QTRY_VERIFY(!w.page->busy());
            QVERIFY(!w.enabled("offlineOpen"));
            QVERIFY(download(w, address()));
            QVERIFY2(w.offers->item(0)->text().contains(QStringLiteral("已是最新")), qPrintable(w.offers->item(0)->text()));
            QVERIFY2(stopServer(), "服务端应能正常退出");  // 从这里开始没有服务端

            QVERIFY(w.selectMap("city"));
            QVERIFY2(w.maps->currentItem()->text().contains("2026.12.24") && w.maps->currentItem()->text().contains(QStringLiteral("测试城")), qPrintable(w.maps->currentItem()->text()));
            w.click("offlineOpen");
            QCOMPARE(w.window.currentPageId(), QStringLiteral("map"));
            auto* flow = w.window.workflow();
            QTRY_VERIFY_WITH_TIMEOUT(flow->state().network && !flow->busy(), 10000);
            // 看图
            auto* canvas = w.window.findChild<QWidget*>("mapRenderCanvas");
            QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool() && canvas->property("realDataset").toBool(), 20000);
            // 搜索
            const auto parking = app::findNearestPlace(flow->activeDataset()->cachePath, QStringLiteral("停车场"), QPointF(114.300, 30.593));
            QVERIFY(parking && parking->name == QStringLiteral("东头停车场"));
            // 规划
            flow->setEndpoint(true, QPointF(114.3001, 30.593));
            flow->setEndpoint(false, parking->geo);
            flow->plan(*flow->startPoint(), *flow->endPoint());
            QTRY_VERIFY_WITH_TIMEOUT(!flow->busy(), 10000);
            QVERIFY2(flow->lastResult().ok, qPrintable(flow->status()));
            QVERIFY(std::abs(flow->lastResult().distanceM - 930) < 30);
            // 导航到达（模拟定位，真实匹配）
            auto* drive = w.window.findChild<ui::SimulatedDrive*>("simulatedDrive");
            drive->setAutoTick(false);
            QVERIFY2(drive->start(), qPrintable(drive->lastError()));
            QVERIFY(QTest::qWaitFor([&] { return !flow->liveNavigation().preparing; }, 20000));
            drive->setSpeedMultiplier(4);
            for (int i = 0; i < 300 && !drive->arrived(); ++i) {
                drive->tick(250);
                QVERIFY(QTest::qWaitFor([&] { return flow->navigationTaskCount() == 0; }, 3000));
            }
            QVERIFY2(drive->arrived(), qPrintable(flow->status()));
            drive->stop();
        }
        // 重新启动程序，仍然没有服务端：自动恢复这张地图；服务器地址记住，令牌不保存。
        Window again(imports);
        QCOMPARE(again.page->findChild<QLineEdit*>("offlineSourceInput")->text(), address());
        QVERIFY(again.page->findChild<QLineEdit*>("offlineToken")->text().isEmpty());
        QVERIFY(again.window.restoreLastMap());
        QTRY_VERIFY_WITH_TIMEOUT(again.window.workflow()->state().network && !again.window.workflow()->busy(), 10000);
        QTRY_VERIFY(!again.page->busy());
        again.click("offlineCheckUpdates");
        QTRY_VERIFY_WITH_TIMEOUT(!again.page->busy(), 10000);
        QVERIFY2(again.source->text().contains(QStringLiteral("无法连接")) && again.source->text().contains(QStringLiteral("仍可使用")), qPrintable(again.source->text()));
        QVERIFY(again.window.workflow()->state().network);
        const QByteArray settings = [&] { QFile f(dir_->filePath("client/storage.db")); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
        QVERIFY(!settings.isEmpty() && !settings.contains(kToken));
    }

    // 真实数据验收（默认跳过）：P1_REAL_DATASET_DIR 指向 p1-map-publish 生成的数据目录，
    // 其中的 hubei、singapore 逐个下载，关闭服务端后搜索、规划并导航到达；输出各步耗时与内存。
    // 设置 P1_CAPTURE_DIR 时另存离线地图页截图。
    void realDataJourney_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QPointF>("start");
        QTest::newRow("hubei") << "hubei" << QPointF(114.305, 30.593);
        QTest::newRow("singapore") << "singapore" << QPointF(103.850, 1.290);
    }
    void realDataJourney() {
        const QString data = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (data.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        QFETCH(QString, id);
        QFETCH(QPointF, start);
        QVERIFY(QFile::link(data, dir_->filePath("data")));
        QVERIFY(startServer());
        Window w(dir_->filePath("empty-imports"));
        w.window.resize(1440, 900);
        QElapsedTimer clock;
        auto report = [&](const char* step) { qInfo().noquote() << id << step << clock.restart() << "ms"; };
        QTRY_VERIFY(!w.page->busy());
        w.connectTo(address(), kToken);
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 10000);
        int row = -1;
        for (int i = 0; i < w.offers->count(); ++i) if (w.offers->item(i)->text().contains("（" + id + "）")) row = i;
        QVERIFY2(row >= 0, qPrintable(w.source->text()));
        w.offers->setCurrentRow(row);
        QSignalSpy finished(w.page, &app::OfflinePage::taskCompleted);
        const QString captures = qEnvironmentVariable("P1_CAPTURE_DIR");
        if (!captures.isEmpty())
            connect(w.page->findChild<storage::AsyncStorageService*>(), &storage::AsyncStorageService::taskProgress, &w.window, [&, saved = false](qint64, int percent, const QString&) mutable {
                if (saved || percent < 40) return;
                saved = true;
                QCoreApplication::processEvents();
                w.window.grab().save(captures + "/offline-download-" + id + ".png");
            });
        clock.start();
        w.click("offlineUpdate");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 120000);
        QVERIFY2(finished[0][1].toBool(), qPrintable(finished[0][2].toString()));
        report("下载、校验并启用");
        QTRY_VERIFY(!w.page->busy());
        QVERIFY(stopServer());
        QVERIFY(w.selectMap(id));
        if (!captures.isEmpty()) {
            w.window.grab().save(captures + "/offline-light-" + id + ".png");
            w.theme.setDark(true);
            QTest::qWait(200);
            w.window.grab().save(captures + "/offline-dark-" + id + ".png");
            w.window.resize(1024, 720);
            QTest::qWait(200);
            w.window.grab().save(captures + "/offline-dark-compact-" + id + ".png");
            w.theme.setDark(false);
        }
        clock.restart();
        w.click("offlineOpen");
        auto* flow = w.window.workflow();
        QTRY_VERIFY_WITH_TIMEOUT(flow->state().network && !flow->busy(), 30000);
        report("打开地图（路网就绪）");
        auto* canvas = w.window.findChild<QWidget*>("mapRenderCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool() && canvas->property("realDataset").toBool(), 60000);
        report("底图完整（首次含建索引）");
        const auto target = app::findNearestPlace(flow->activeDataset()->cachePath, QStringLiteral("医院"), start);
        QVERIFY(target);
        report("搜索最近的医院");
        qInfo().noquote() << id << "目的地" << target->name << qRound(target->distanceM) << "米";
        flow->plan(start, target->geo);
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy(), 30000);
        QVERIFY2(flow->lastResult().ok && flow->lastResult().distanceM > 100, qPrintable(flow->status()));
        report("规划");
        qInfo().noquote() << id << "路线" << qRound(flow->lastResult().distanceM) << "米";
        auto* drive = w.window.findChild<ui::SimulatedDrive*>("simulatedDrive");
        drive->setAutoTick(false);
        QVERIFY2(drive->start(), qPrintable(drive->lastError()));
        QVERIFY(QTest::qWaitFor([&] { return !flow->liveNavigation().preparing; }, 30000));
        drive->setSpeedMultiplier(4);
        int ticks = 0;
        for (; ticks < 1500 && !drive->arrived(); ++ticks) {
            drive->tick(250);
            QVERIFY(QTest::qWaitFor([&] { return flow->navigationTaskCount() == 0; }, 5000));
        }
        QVERIFY2(drive->arrived(), qPrintable(flow->status()));
        qInfo().noquote() << id << "到达：模拟" << ticks << "秒，重算" << drive->rerouteCount() << "次，播报" << drive->spokenLog().size() << "条";
        report("导航到达（加速）");
        drive->stop();
        QFile status("/proc/self/status");
        if (status.open(QIODevice::ReadOnly))
            for (const auto& line : status.readAll().split('\n')) if (line.startsWith("VmRSS") || line.startsWith("VmHWM")) qInfo().noquote() << id << line.simplified();
    }

    // 导航中更新：先下载完，等停止导航后再替换，并重新打开地图。
    void updateWaitsForNavigation() {
        QVERIFY(publish("2026.12.24", cityOsm()));
        QVERIFY(startServer());
        Window w(dir_->filePath("empty-imports"));
        QTRY_VERIFY(!w.page->busy());
        QVERIFY(download(w, address()));
        QVERIFY(w.selectMap("city"));
        w.click("offlineOpen");
        auto* flow = w.window.workflow();
        QTRY_VERIFY_WITH_TIMEOUT(flow->state().network && !flow->busy(), 10000);
        const QString file = flow->activeDataset()->cachePath;
        flow->plan(QPointF(114.3001, 30.593), QPointF(114.3098, 30.593));
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy() && !flow->state().route.isEmpty(), 10000);
        auto* drive = w.window.findChild<ui::SimulatedDrive*>("simulatedDrive");
        QVERIFY(drive->start());

        // 导航中不能删除。
        w.window.setCurrentPage("offline");
        QVERIFY(w.selectMap("city"));
        w.click("offlineRemove");
        auto* blocked = w.page->findChild<ui::Dialog*>("offlineRemoveBlocked");
        QVERIFY(blocked && blocked->text().contains(QStringLiteral("停止导航")));
        blocked->close();
        QVERIFY(QFileInfo::exists(file));

        QVERIFY(publish("2026.12.25", cityOsm(R"(<node id="501" lat="30.5931" lon="114.3002"><tag k="amenity" v="fuel"/><tag k="name" v="新加油站"/></node>)")));
        QTest::qWait(1100);
        w.connectTo(address(), kToken);
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 10000);
        w.offers->setCurrentRow(0);
        QVERIFY(w.enabled("offlineUpdate"));
        // 打开地图和导航不改动文件，因此只需下载与上一版的差量，界面显示的是实际下载大小。
        QFile served(dir_->filePath("data/city/manifest.json")), used(file);
        QVERIFY(served.open(QIODevice::ReadOnly) && used.open(QIODevice::ReadOnly));
        const auto map = QJsonDocument::fromJson(served.readAll()).object()["files"].toArray().at(0).toObject();
        const auto delta = map["deltas"].toArray().at(0).toObject();
        QCOMPARE(delta["from"].toString().toLatin1(), QCryptographicHash::hash(used.readAll(), QCryptographicHash::Sha256).toHex());
        QVERIFY(delta["bytes"].toDouble() < map["bytes"].toDouble() / 2);
        const QString size = QLocale(QLocale::Chinese).formattedDataSize(qint64(delta["bytes"].toDouble()), 1, QLocale::DataSizeTraditionalFormat);
        QVERIFY2(w.offers->item(0)->text().contains(QStringLiteral("需下载 ") + size), qPrintable(w.offers->item(0)->text()));
        if (const QString captures = qEnvironmentVariable("P1_CAPTURE_DIR"); !captures.isEmpty()) w.window.grab().save(captures + "/offline-update.png");
        QSignalSpy finished(w.page, &app::OfflinePage::taskCompleted);
        w.click("offlineUpdate");
        QTRY_VERIFY2_WITH_TIMEOUT(w.stage->text().contains(QStringLiteral("停止导航后")), qPrintable(w.stage->text()), 10000);
        QTest::qWait(600);
        QCOMPARE(finished.count(), 0);
        QVERIFY(drive->active() && flow->state().network);
        QVERIFY(data::ImportedDataset(file).findPois(QStringLiteral("新加油站")).isEmpty());  // 旧版本仍在使用

        drive->stop();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QVERIFY2(finished[0][1].toBool(), qPrintable(finished[0][2].toString()));
        QCOMPARE(data::ImportedDataset(file).findPois(QStringLiteral("新加油站")).size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(flow->activeDataset() && flow->state().network && !flow->busy(), 10000);  // 自动重新打开
        QCOMPARE(w.window.currentPageId(), QStringLiteral("offline"));

        // 删除正在显示的地图：确认框说明影响，删除后地图清空。
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 10000);
        QVERIFY(w.selectMap("city"));
        w.click("offlineRemove");
        auto* confirm = w.page->findChild<ui::Dialog*>("offlineRemoveConfirm");
        QVERIFY(confirm && confirm->text().contains(QStringLiteral("正在使用")));
        for (auto* b : confirm->findChildren<QPushButton*>()) if (b->text().contains(QStringLiteral("删除"))) { b->click(); break; }
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QVERIFY(finished[1][1].toBool() && !QFileInfo::exists(file) && !flow->state().network);
        QVERIFY(w.window.userData()->preference(app::UserDataService::kScopeApp, app::UserDataService::kLastDataset).isEmpty());
    }

    // 等待期间取消：旧地图不变，再次更新时不重新下载。
    void cancelWhileWaiting() {
        QVERIFY(publish("2026.12.24", cityOsm()));
        QVERIFY(startServer());
        Window w(dir_->filePath("empty-imports"));
        QTRY_VERIFY(!w.page->busy());
        QVERIFY(download(w, address()));
        w.page->setMapUsageQuery([](const app::ImportResult&) { return app::OfflinePage::MapUsage{true, QStringLiteral("正在导航")}; });
        QVERIFY(publish("2026.12.25", cityOsm("<!-- v2 --><node id=\"600\" lat=\"30.5932\" lon=\"114.305\"><tag k=\"amenity\" v=\"cafe\"/></node>")));
        QTest::qWait(1100);
        w.connectTo(address(), kToken);
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 10000);
        w.offers->setCurrentRow(0);
        QSignalSpy finished(w.page, &app::OfflinePage::taskCompleted);
        w.click("offlineUpdate");
        QTRY_VERIFY_WITH_TIMEOUT(w.stage->text().contains(QStringLiteral("停止导航后")), 10000);
        w.click("offlineCancel");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
        QVERIFY(!finished[0][1].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 10000);
        QVERIFY(w.selectMap("city") && w.maps->currentItem()->text().contains("2026.12.24"));

        server_->readAllStandardError();
        w.page->setMapUsageQuery({});
        w.offers->setCurrentRow(0);
        w.click("offlineUpdate");
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 10000);
        QVERIFY2(finished[1][1].toBool(), qPrintable(finished[1][2].toString()));
        server_->waitForReadyRead(300);
        QVERIFY(!server_->readAllStandardError().contains("/file"));
    }

    void connectionProblemsAreExplained() {
        QVERIFY(publish("2026.12.24", cityOsm()));
        QVERIFY(startServer());
        Window w(dir_->filePath("empty-imports"));
        QTRY_VERIFY(!w.page->busy());
        w.connectTo(address(), QStringLiteral("wrong"));
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 10000);
        QVERIFY2(w.source->text().contains(QStringLiteral("令牌")), qPrintable(w.source->text()));
        QCOMPARE(w.offers->count(), 0);
        QVERIFY(!w.enabled("offlineUpdate"));
        w.connectTo(QStringLiteral("http://user:secret@127.0.0.1"), {});
        QVERIFY2(w.source->text().contains(QStringLiteral("不能包含")) && !w.source->text().contains("secret"), qPrintable(w.source->text()));
        // 服务器接受连接但不回复：可以取消，关闭窗口也不等它超时。
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        QElapsedTimer clock;
        clock.start();
        w.connectTo(QStringLiteral("http://127.0.0.1:%1").arg(silent.serverPort()), {});
        QVERIFY(w.page->busy() && w.enabled("offlineCancel"));
        QTest::qWait(300);
        QVERIFY(w.page->busy());
        w.click("offlineCancel");
        QTRY_VERIFY_WITH_TIMEOUT(!w.page->busy(), 2000);
        QVERIFY2(w.source->text().contains(QStringLiteral("已取消")), qPrintable(w.source->text()));
        {
            Window closing(dir_->filePath("empty-imports"));
            QTRY_VERIFY(!closing.page->busy());
            closing.connectTo(QStringLiteral("http://127.0.0.1:%1").arg(silent.serverPort()), {});
            QTest::qWait(200);
        }
        QVERIFY2(clock.elapsed() < 6000, qPrintable(QString::number(clock.elapsed())));
        w.connectTo(address(), kToken);
        const QByteArray log = server_->readAllStandardError();
        QVERIFY(!log.contains(kToken) && !log.contains("wrong"));
    }
};

QTEST_MAIN(OfflineMapTests)
#include "OfflineMapTests.moc"
