// 在线地图：底图、搜索、规划与本地逐项比较；断线、恢复、超时、取消和错误说明；桌面窗口全流程。
// 需要跨进程的部分启动真正的 p1-map-server 程序，其余在测试进程内运行同一个 MapServer。
#include "OnlineTestSupport.h"

#include "app/MainWindow.h"
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "app/user/OfflinePage.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include "protocol/Protocol.h"
#include "remote/HttpPackageSource.h"
#include "remote/RemoteMap.h"
#include "server/DatasetPublisher.h"
#include "server/MapServer.h"
#include "ui/common/MapFont.h"
#include "ui/common/Theme.h"
#include "ui/map/LocalTiles.h"
#include "ui/map/TilePyramid.h"

#include <QAction>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QProcess>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>

#include <mutex>
#include <thread>

using namespace p1;
using namespace p1::test;

namespace {
QByteArray routeJson(const QString& id, QPointF a, QPointF b, bool driving = false) { return protocol::routeQueryBody({id, a, b, driving}); }

struct Planned { bool ok = false; QVector<QPointF> route; double distance = 0; QString error; };
Planned plan(const app::MapDataSource& map, QPointF a, QPointF b, bool driving, app::RouteAlgorithm algorithm = app::RouteAlgorithm::ContractionHierarchy) {
    try {
        const auto r = map.planRoute({a, b, driving ? app::RouteMode::Driving : app::RouteMode::General, algorithm, {}}, noCancel());
        return {true, r.route, r.distanceM, {}};
    } catch (const std::exception& e) { return {false, {}, 0, QString::fromUtf8(e.what())}; }
}
// 接口保留 7 位小数和 0.1 米。
QString difference(const Planned& local, const Planned& online) {
    if (local.ok != online.ok) return QStringLiteral("一方成功一方失败：%1 / %2").arg(local.error, online.error);
    if (!local.ok) return local.error == online.error ? QString() : QStringLiteral("原因不同：%1 / %2").arg(local.error, online.error);
    if (std::abs(local.distance - online.distance) > 0.051) return QStringLiteral("距离 %1 / %2").arg(local.distance).arg(online.distance);
    if (local.route.size() != online.route.size()) return QStringLiteral("点数 %1 / %2").arg(local.route.size()).arg(online.route.size());
    for (int i = 0; i < local.route.size(); ++i)
        if (std::abs(local.route[i].x() - online.route[i].x()) > 6e-8 || std::abs(local.route[i].y() - online.route[i].y()) > 6e-8) return QStringLiteral("第 %1 点不同").arg(i);
    return {};
}
}  // namespace

class OnlineMapTests : public QObject, private test::ServerFixture {
    Q_OBJECT
private:
    static std::shared_ptr<app::LocalMapSource> openLocal(const QString& file, const data::OsmxBounds& area) {
        const data::ImportedDataset set(file);
        return std::make_shared<app::LocalMapSource>(set.summary(), app::NavigationWorkflow::buildNetwork(set.roads(area)));
    }

private slots:
    void initTestCase() { QGuiApplication::setFont(ui::defaultFont()); }
    void init() {
        setUp();
    }
    void cleanup() { tearDown(); }

    // 路线只取决于起终点，与地图上加载过哪里无关（决定 3）。
    void routeDoesNotDependOnLoadedArea() {
        const QString file = importCity(cityOsm(40));
        const auto small = openLocal(file, {30.590, 114.300, 30.594, 114.305, true}), large = openLocal(file, {30.58, 114.29, 30.64, 114.36, true});
        QRandomGenerator random(7);
        int routes = 0;
        for (int i = 0; i < 60; ++i) {
            const auto point = [&] { return QPointF(114.300 + random.generateDouble() * 0.04, 30.590 + random.generateDouble() * 0.034); };
            const auto a = point(), b = point();
            const auto first = plan(*small, a, b, i % 2), second = plan(*large, a, b, i % 2);
            const auto problem = difference(first, second);
            QVERIFY2(problem.isEmpty(), qPrintable(problem));
            routes += first.ok;
        }
        QVERIFY(routes > 40);
    }

    // 底图逐像素、路线逐点、搜索逐项与本地相同。
    void onlineEqualsLocal() {
        const QString file = importCity(cityOsm(40));
        QVERIFY(publish(file));
        QVERIFY(start());
        const auto online = openRemote();
        QVERIFY(online);
        const auto local = openLocal(file, {30.590, 114.300, 30.600, 114.310, true});

        for (double density : {1.0, 1.5, 2.0}) {
            const auto a = local->openTiles(dir_->filePath("local-tiles"), density), b = online->openTiles(dir_->filePath("online-tiles"), density);
            QCOMPARE(a->pixelSize(), b->pixelSize());
            const QString problem = offThread([&]() -> QString {
                a->prepare(noCancel()); b->prepare(noCancel());
                int drawn = 0;
                for (int z : {0, 9, 12, 14, 16, 17}) {
                    const double n = std::ldexp(1., z);
                    const auto p = ui::mapProject({114.3035, 30.5935});
                    const int x = int((p.x() / ui::kTileWorldMetres + .5) * n), y = int((.5 - p.y() / ui::kTileWorldMetres) * n);
                    for (int dx = -1; dx <= 1; ++dx) for (bool dark : {false, true}) for (bool names : {true, false}) {
                        const ui::TileId t{z, std::clamp(x + dx, 0, int(n) - 1), y, dark, names};
                        const auto left = a->load(t, noCancel()).convertToFormat(QImage::Format_RGB32), right = b->load(t, noCancel()).convertToFormat(QImage::Format_RGB32);
                        if (left != right) return QStringLiteral("瓦片不同：%1/%2/%3 dark=%4 names=%5").arg(z).arg(t.x).arg(t.y).arg(dark).arg(names);
                        drawn += left.pixel(0, 0) != left.pixel(left.width() / 2, left.height() / 2);
                    }
                }
                // 很远的地方：服务端返回 404，显示为纯底色，与本地相同。
                const ui::TileId far{12, 100, 100, false, true};
                if (a->load(far, noCancel()).convertToFormat(QImage::Format_RGB32) != b->load(far, noCancel()).convertToFormat(QImage::Format_RGB32)) return QStringLiteral("范围外的瓦片不同");
                return drawn > 0 ? QString() : QStringLiteral("没有画出内容");
            });
            QVERIFY2(problem.isEmpty(), qPrintable(problem));
        }
        QVERIFY(logText().contains(" 404 "));

        QRandomGenerator random(11);
        int ok = 0, failed = 0;
        for (int i = 0; i < 120; ++i) {
            const auto point = [&] { return QPointF(114.297 + random.generateDouble() * 0.046, 30.587 + random.generateDouble() * 0.04); };
            const auto a = point(), b = i % 20 == 0 ? QPointF(114.3005, 30.6400) : point();  // 偶尔去不相连的地方
            const auto here = offThread([&] { return plan(*local, a, b, i % 2, app::RouteAlgorithm::AStar); }), there = offThread([&] { return plan(*online, a, b, i % 2); });
            const auto problem = difference(here, there);
            QVERIFY2(problem.isEmpty(), qPrintable(QStringLiteral("第 %1 对：%2").arg(i).arg(problem)));
            (here.ok ? ok : failed)++;
        }
        QVERIFY(ok > 80 && failed >= 3);

        for (const QString& text : {QStringLiteral("停车场"), QStringLiteral("测试"), QStringLiteral("没有这个")}) {
            const QPointF origin(114.303, 30.592);
            const auto here = offThread([&] { return local->searchPlaces(text, origin, 20, noCancel()); }), there = offThread([&] { return online->searchPlaces(text, origin, 20, noCancel()); });
            QCOMPARE(there.size(), here.size());
            for (int i = 0; i < here.size(); ++i) {
                QCOMPARE(there[i].poi.name, here[i].poi.name);
                QCOMPARE(there[i].poi.osmId, here[i].poi.osmId);
                QVERIFY(std::abs(there[i].distanceM - here[i].distanceM) < 0.06);
            }
        }
    }

    void routeAndPlaceErrors() {
        QVERIFY(publish(importCity(cityOsm(12))));
        QVERIFY(start());
        const QPointF a(114.3005, 30.5905), b(114.3080, 30.5970);
        const auto ok = send(port_, "POST", "/routes", routeJson("city", a, b, true));
        QCOMPARE(ok.status, 200);
        const auto route = QJsonDocument::fromJson(ok.body).object();
        QVERIFY(route["polyline"].toArray().size() > 2 && route["polyline"].toArray()[0].toObject().contains("latitude"));
        QCOMPARE(route["maneuvers"].toArray().last().toObject()["type"].toString(), QStringLiteral("arrive"));
        QVERIFY(route["maneuvers"].toArray().size() >= 2 && route["maneuvers"].toArray()[0].toObject()["instruction"].toString().contains(QStringLiteral("转")));
        QCOMPARE(route["speedLimits"].toArray()[0].toObject()["limitKmh"].toInt(), 40);
        QCOMPARE(QJsonDocument::fromJson(send(port_, "POST", "/routes", routeJson("city", a, b)).body).object()["speedLimits"].toArray().size(), 0);

        const auto expect = [&](const Reply& r, int status, const char* code) {
            if (r.status == status && r.code() == QLatin1String(code)) return true;
            qWarning() << r.status << r.code() << r.body.left(300);
            return false;
        };
        QVERIFY(expect(send(port_, "POST", "/routes", routeJson("city", QPointF(100, 10), b)), 422, "NO_ROAD_NEARBY"));
        QVERIFY(expect(send(port_, "POST", "/routes", routeJson("city", QPointF(100, 10), QPointF(100.01, 10))), 422, "NO_ROAD_NEARBY"));
        QVERIFY(expect(send(port_, "POST", "/routes", routeJson("city", a, QPointF(114.3005, 30.6400))), 422, "NO_ROUTE"));
        QVERIFY(expect(send(port_, "POST", "/routes", routeJson("city", a, a)), 422, "POINTS_TOO_CLOSE"));
        QVERIFY(expect(send(port_, "POST", "/routes", routeJson("none", a, b)), 404, "DATASET_NOT_FOUND"));
        QVERIFY(expect(send(port_, "GET", "/routes"), 405, "METHOD_NOT_ALLOWED"));
        QVERIFY(expect(send(port_, "POST", "/routes", routeJson("city", a, b), "text/plain"), 400, "INVALID_REQUEST"));
        for (const QByteArray body : {"", "[]", "{", "{\"datasetId\":\"city\"}", "{\"datasetId\":\"city\",\"origin\":{\"latitude\":\"30\",\"longitude\":114},\"destination\":{\"latitude\":30,\"longitude\":114},\"mode\":\"general\"}",
                                      "{\"datasetId\":\"city\",\"origin\":{\"latitude\":300,\"longitude\":114},\"destination\":{\"latitude\":30,\"longitude\":114},\"mode\":\"general\"}",
                                      "{\"datasetId\":\"city\",\"origin\":{\"latitude\":30,\"longitude\":114},\"destination\":{\"latitude\":30,\"longitude\":114},\"mode\":\"fly\"}"})
            QVERIFY2(expect(send(port_, "POST", "/routes", body), 400, "INVALID_REQUEST"), body.constData());

        const auto places = send(port_, "POST", "/datasets/city/pois/search", protocol::poiQueryBody({{}, QStringLiteral("停车场"), a, 3}));
        const auto found = QJsonDocument::fromJson(places.body).object();
        QCOMPARE(found["pois"].toArray().size(), 3);
        QVERIFY(found["truncated"].toBool() && found["pois"].toArray()[0].toObject()["kindLabel"].toString() == QStringLiteral("停车场"));
        QVERIFY(found["pois"].toArray()[0].toObject()["distanceMeters"].toDouble() <= found["pois"].toArray()[2].toObject()["distanceMeters"].toDouble());
        const auto tagged = send(port_, "GET", "/datasets/city/pois?category=amenity:fuel&limit=50");
        QCOMPARE(QJsonDocument::fromJson(tagged.body).object()["pois"].toArray().size(), 13);
        QVERIFY(QJsonDocument::fromJson(tagged.body).object()["pois"].toArray()[0].toObject()["distanceMeters"].isNull());
        const auto named = send(port_, "GET", "/datasets/city/pois?query=" + QByteArray("加油站12").toPercentEncoding());
        QCOMPARE(QJsonDocument::fromJson(named.body).object()["pois"].toArray().size(), 1);
        for (const QByteArray bad : {"", "?limit=5", "?query=a&category=b", "?query=a&limit=0", "?query=a&limit=51", "?query=a&limit=x", "?category=xyz"})
            QVERIFY2(expect(send(port_, "GET", "/datasets/city/pois" + bad), 400, "INVALID_REQUEST"), bad.constData());
        QVERIFY(expect(send(port_, "GET", "/datasets/none/pois?query=a"), 404, "DATASET_NOT_FOUND"));

        for (const QByteArray bad : {"/19/0/0.png", "/2/4/0.png", "/2/0/-1.png", "/a/0/0.png", "/2/0/0.png?theme=red", "/2/0/0.png?size=300", "/2/0/0.png?names=1", "/99999999/0/0.png"})
            QVERIFY2(expect(send(port_, "GET", "/tiles/city" + bad), 400, "INVALID_TILE"), bad.constData());
        QVERIFY(expect(send(port_, "GET", "/tiles/city/2/0/0.gif"), 404, "NOT_FOUND"));
        QVERIFY(expect(send(port_, "GET", "/tiles/none/2/0/0.png"), 404, "DATASET_NOT_FOUND"));
        QVERIFY(expect(send(port_, "GET", "/tiles/city/0/0/0.png?v=old"), 409, "DATASET_CHANGED"));
        const auto tile = send(port_, "GET", "/tiles/city/0/0/0.png");
        QVERIFY(tile.status == 200 && tile.body.startsWith("\x89PNG") && tile.head.contains("max-age=300"));

        // 日志里没有位置、搜索文字和查询参数。
        const QByteArray log = logText();
        for (const char* secret : {"114.3", "30.59", "停车场", "%E5", "query=", "city"}) QVERIFY2(!log.contains(secret) || QByteArray(secret) == "city", secret);
        QVERIFY(log.contains("POST /routes 200"));
    }

    // 规划很慢或客户端离开时：按时返回 504、立即停止计算，其他接口不受影响。
    void slowRoutesAreCancelled() {
        QVERIFY(publish(importCity(cityOsm(220))));  // 约 4.8 万个路口
        const QPointF a(114.5280, 30.7860), b(114.3000, 30.6400);  // 终点所在的小路不连通：会逐步扩大区域，用时较长
        QVERIFY(start([](auto& o) { o.routeThreads = 1; }));
        QElapsedTimer clock;
        clock.start();
        const auto whole = send(port_, "POST", "/routes", routeJson("city", a, b));
        const qint64 single = clock.elapsed();
        QCOMPARE(whole.code(), QStringLiteral("NO_ROUTE"));
        qInfo() << "单条规划" << single << "ms";
        if (single < 150) QSKIP("这台机器太快，无法观察取消");

        // 五个客户端提交后立即断开；随后的请求不必等它们算完。
        for (int i = 0; i < 5; ++i) {
            QTcpSocket s;
            s.connectToHost(QHostAddress::LocalHost, port_);
            QVERIFY(s.waitForConnected());
            const QByteArray body = routeJson("city", a, b);
            s.write("POST /api/v1/routes HTTP/1.1\r\nHost: localhost\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
            QVERIFY(s.waitForBytesWritten());
            QTest::qWait(20);
            clock.restart();
            QCOMPARE(send(port_, "GET", "/health").status, 200);
            QVERIFY(clock.elapsed() < 100);  // 另一组线程，不受规划影响
            s.abort();
        }
        clock.restart();
        QCOMPARE(send(port_, "POST", "/routes", routeJson("city", a, b)).status, 422);
        QVERIFY2(clock.elapsed() < single * 3, qPrintable(QStringLiteral("%1 / %2 ms").arg(clock.elapsed()).arg(single)));

        // 客户端超时与取消。
        const auto online = openRemote();
        auto cancel = noCancel();
        QTimer::singleShot(60, this, [cancel] { *cancel = true; });
        clock.restart();
        const QString error = offThread([&]() -> QString { try { online->planRoute({a, b, app::RouteMode::General, {}, {}}, cancel); return {}; } catch (const std::exception& e) { return QString::fromUtf8(e.what()); } });
        QCOMPARE(error, QStringLiteral("已取消"));
        QVERIFY(clock.elapsed() < 400);

        // 停止服务时不等正在进行的规划。
        std::thread waiting([&] { send(port_, "POST", "/routes", routeJson("city", a, b)); });
        QTest::qWait(60);
        clock.restart();
        server_->stop();
        QVERIFY2(clock.elapsed() < single, qPrintable(QString::number(clock.elapsed())));
        waiting.join();

        port_ = 0;
        QVERIFY(start([](auto& o) { o.routeTimeoutMs = 60; }));
        clock.restart();
        const auto late = send(port_, "POST", "/routes", routeJson("city", a, b));
        QCOMPARE(late.status, 504);
        QCOMPARE(late.code(), QStringLiteral("TIMEOUT"));
        QVERIFY(clock.elapsed() < single);
        // 不论停在哪一步，取消都不能被当成“没有路线”。
        const auto map = openLocal(QDir(dir_->filePath("imports")).entryInfoList({"*.sqlite"}).first().absoluteFilePath(), {30.590, 114.300, 30.594, 114.305, true});
        for (int delay = 5; delay < single / 2; delay += std::max<int>(12, int(single) / 14)) {
            auto token = noCancel();
            std::thread stopper([&] { std::this_thread::sleep_for(std::chrono::milliseconds(delay)); *token = true; });
            QString problem;
            try { map->planRoute({a, b, app::RouteMode::Driving, app::RouteAlgorithm::AStar, {}}, token); }
            catch (const app::RoutePlanError& e) { if (*token) problem = QString::fromUtf8(e.what()); }
            catch (const std::exception&) {}
            stopper.join();
            QVERIFY2(problem.isEmpty(), qPrintable(QStringLiteral("%1 ms：%2").arg(delay).arg(problem)));
        }
    }

    void limitsPreparationAndUpdates() {
        const QString file = importCity(cityOsm(60));
        QVERIFY(publish(file));
        QVERIFY(start([](auto& o) { o.tilesPerSecond = 5; }, false));
        // 准备期间返回 MAP_PREPARING；客户端自动等待，不报错。
        const auto early = send(port_, "GET", "/tiles/city/0/0/0.png");
        QVERIFY(early.status == 200 || early.code() == QLatin1String("MAP_PREPARING"));
        const auto online = openRemote();
        QVERIFY(online);
        const auto tiles = online->openTiles(dir_->filePath("online-tiles"), 1.0);
        QVERIFY(!offThread([&] { tiles->prepare(noCancel()); return tiles->load({14, 13394, 6717, false, true}, noCancel()); }).isNull());
        int limited = 0;
        for (int i = 0; i < 20; ++i) limited += send(port_, "GET", "/tiles/city/0/0/0.png").status == 429;
        QVERIFY(limited >= 5);
        QCOMPARE(send(port_, "GET", "/health").status, 200);  // 与其他接口分开计数

        const auto old = send(port_, "GET", "/datasets");
        QVERIFY(publish(importCity(cityOsm(60, "<!-- 2 --><node id=\"950000\" lat=\"30.6\" lon=\"114.31\"><tag k=\"amenity\" v=\"cafe\"/></node>"), "city2"), "2026.12.25"));
        QTest::qWait(1200);
        QVERIFY(send(port_, "GET", "/datasets").body != old.body);
        const QString error = offThread([&]() -> QString { try { tiles->load({14, 13395, 6717, false, true}, noCancel()); return {}; } catch (const std::exception& e) { return QString::fromUtf8(e.what()); } });
        QVERIFY2(error.contains(QStringLiteral("重新打开")), qPrintable(error));
        QTRY_VERIFY_WITH_TIMEOUT(server_->mapsReady(), 20000);
        // 旧版本的瓦片缓存已删除，只剩新版本；重启后也不会留下。
        QTRY_COMPARE_WITH_TIMEOUT(QDir(dir_->filePath("server-cache/server-tiles")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1, 5000);
        const auto again = openRemote();
        const auto fresh = again->openTiles(dir_->filePath("online-tiles"), 1.0);
        QVERIFY(!offThread([&] { fresh->prepare(noCancel()); QThread::msleep(1500); return fresh->load({14, 13395, 6717, false, true}, noCancel()); }).isNull());
        const auto cached = QDir(dir_->filePath("online-tiles/online")).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(cached.size(), 1);
        QCOMPARE(QDir(cached.first().absoluteFilePath()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
        QVERIFY(QDir().mkpath(dir_->filePath("server-cache/server-tiles/") + QString(64, 'a')));
        server_.reset();
        port_ = 0;
        QVERIFY(start());
        QCOMPARE(QDir(dir_->filePath("server-cache/server-tiles")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
    }

    // 桌面程序全流程：没有任何本地地图数据；断线后仍显示已加载的部分，恢复后自动补齐。
    void onlineModeInTheWindow() {
        QVERIFY(publish(importCity(cityOsm(40))));
        QVERIFY(startProcess(data()));
        ui::Theme theme;
        app::MainWindow window(theme, nullptr, dir_->filePath("empty-imports"));
        theme.apply(*qApp);
        window.resize(1280, 800);
        window.show();
        window.setCurrentPage("offline");
        auto* page = window.findChild<app::OfflinePage*>("offlinePage");
        QTRY_VERIFY(!page->busy());
        auto* open = page->findChild<QPushButton*>("offlineOpenOnline");
        QVERIFY(!open->isEnabled());
        page->findChild<QLineEdit*>("offlineSourceInput")->setText(address());
        page->findChild<QLineEdit*>("offlineToken")->setText(QLatin1String(kToken));
        page->findChild<QPushButton*>("offlineCheckUpdates")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!page->busy(), 10000);
        page->findChild<QListWidget*>("offlineCandidateList")->setCurrentRow(0);
        QVERIFY2(open->isEnabled(), qPrintable(page->findChild<QLabel*>("offlineSourceLabel")->text()));
        open->click();
        QCOMPARE(window.currentPageId(), QStringLiteral("map"));

        auto* map = window.findChild<QWidget*>("mapPage");
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        auto* flow = window.workflow();
        QTRY_VERIFY2_WITH_TIMEOUT(canvas->property("tilesComplete").toBool() && canvas->property("realDataset").toBool(), qPrintable(canvas->property("mapNotice").toString()), 30000);
        QVERIFY(!flow->state().network && !flow->activeDataset());  // 本机没有路网
        QVERIFY(QDir(dir_->filePath("empty-imports")).entryList({"*.sqlite"}).isEmpty() && QDir(dir_->filePath("client/offline")).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());

        // 搜索
        flow->setEndpoint(true, QPointF(114.3030, 30.5930));
        QSignalSpy results(map, SIGNAL(poiResultsReady()));
        window.findChild<QPushButton*>("poiSearchButton")->click();
        auto* input = window.findChild<QLineEdit*>("poiSearchInput");
        input->setText(QStringLiteral("停车场"));
        QTest::keyClick(input, Qt::Key_Return);
        QTRY_COMPARE_WITH_TIMEOUT(results.count(), 1, 10000);
        QCOMPARE(canvas->property("poiCount").toInt(), 12);
        // 规划
        flow->setEndpoint(false, QPointF(114.3100, 30.6000));
        window.findChild<QPushButton*>("calculateRoute")->click();
        QVERIFY(flow->busy());
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy(), 20000);
        QVERIFY2(flow->lastResult().ok && flow->state().route.size() > 2, qPrintable(flow->status()));
        QTRY_COMPARE(canvas->property("routeCount").toInt(), 1);
        window.findChild<QAction*>("routeModeDriving")->trigger();  // 换模式重新规划
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy() && flow->status().contains(QStringLiteral("行车模式")), 20000);
        // 可以导航；暂不支持的功能禁用并说明原因
        QVERIFY(window.findChild<QPushButton*>("navigationStart")->isEnabled());
        QVERIFY(!window.findChild<QAction*>("map3dLayer")->isEnabled() && !window.findChild<QMenu*>("mapRouteAlgorithmMenu")->isEnabled());
        QVERIFY(window.findChild<QAction*>("map3dLayer")->text().contains(QStringLiteral("下载离线地图")));
        if (const QString captures = qEnvironmentVariable("P1_CAPTURE_DIR"); !captures.isEmpty()) { QTest::qWait(500); window.grab().save(captures + "/online-map-test.png"); }

        // 断线：已显示的保留，说明原因；规划失败但不清空已有路线。
        stopProcess();
        const auto before = flow->state().route;
        flow->plan(QPointF(114.3030, 30.5930), QPointF(114.3150, 30.6100));
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy(), 10000);
        QVERIFY2(!flow->lastResult().ok && flow->status().contains(QStringLiteral("服务器没有运行")), qPrintable(flow->status()));
        QCOMPARE(flow->state().route, before);
        for (int i = 0; i < 4; ++i) QMetaObject::invokeMethod(map, "zoomOut");
        QTRY_VERIFY2_WITH_TIMEOUT(canvas->property("mapNotice").toString().contains(QStringLiteral("服务器没有运行")), qPrintable(canvas->property("mapNotice").toString()), 10000);
        QTRY_VERIFY(!canvas->property("tilesComplete").toBool());
        // 恢复：不用操作，自动继续加载
        QVERIFY(startProcess(data()));
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool(), 20000);
        flow->plan(QPointF(114.3030, 30.5930), QPointF(114.3150, 30.6100));
        QTRY_VERIFY_WITH_TIMEOUT(!flow->busy() && flow->lastResult().ok, 20000);
        QTRY_VERIFY(!canvas->property("mapNotice").toString().contains(QStringLiteral("服务器没有运行")));
    }

    // 真实数据（默认跳过）：没有任何本地地图的桌面程序，在线打开湖北，看图、搜索、规划。
    void realDataWindow() {
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        QVERIFY(startProcess(published));
        const auto offer = openRemote(QStringLiteral("hubei"), kToken);
        QVERIFY(offer);
        // 等服务端准备好，之后只测客户端看到的速度。
        offThread([&] { const auto t = offer->openTiles(dir_->filePath("probe"), 1.0); t->prepare(noCancel()); return t->load({0, 0, 0, false, true}, noCancel()).isNull(); });
        ui::Theme theme;
        app::MainWindow window(theme, nullptr, dir_->filePath("empty-imports"));
        theme.apply(*qApp);
        window.resize(1440, 900);
        window.show();
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        auto* flow = window.workflow();
        const auto settled = [&] { return QTest::qWaitFor([&] { return canvas->property("tilesComplete").toBool() && canvas->property("realDataset").toBool(); }, 30000); };
        const auto save = [&](const char* name) { if (const QString d = qEnvironmentVariable("P1_CAPTURE_DIR"); !d.isEmpty()) { QTest::qWait(400); window.grab().save(d + "/" + name); } };
        QElapsedTimer clock;
        clock.start();
        flow->openMap(offer);
        window.setCurrentPage("map");
        QVERIFY(settled());
        qInfo() << "在线打开到底图完整" << clock.restart() << "ms";
        flow->setEndpoint(true, QPointF(114.3050, 30.5930));
        flow->setEndpoint(false, QPointF(114.3550, 30.5450));
        flow->setRouteMode(app::RouteMode::Driving);
        clock.restart();
        flow->plan(*flow->startPoint(), *flow->endPoint());
        QVERIFY(QTest::qWaitFor([&] { return !flow->busy(); }, 30000));
        QVERIFY2(flow->lastResult().ok, qPrintable(flow->status()));
        qInfo().noquote() << "规划" << clock.restart() << "ms：" << flow->status();
        window.findChild<QAction*>("fitNavigationResult")->trigger();
        QTest::qWait(400);
        QVERIFY(settled());
        qInfo() << "换到全程视野，底图完整" << clock.restart() << "ms";
        save("online-route-light.png");
        theme.setDark(true);
        QTest::qWait(400);
        QVERIFY(settled());
        save("online-route-dark.png");
        QFile status("/proc/self/status");
        if (status.open(QIODevice::ReadOnly)) for (const auto& line : status.readAll().split('\n')) if (line.startsWith("VmHWM")) qInfo().noquote() << "客户端" << line.simplified();
        QFile serverStatus(QStringLiteral("/proc/%1/status").arg(process_->processId()));
        if (serverStatus.open(QIODevice::ReadOnly)) for (const auto& line : serverStatus.readAll().split('\n')) if (line.startsWith("VmHWM")) qInfo().noquote() << "服务端" << line.simplified();
    }

    // 真实数据（默认跳过）：P1_REAL_DATASET_DIR 为发布目录。启动真正的服务端程序，
    // 比较底图和随机起终点的路线，并输出耗时。
    void realDataParity_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QRectF>("area");  // 经度、纬度、宽、高
        QTest::newRow("hubei") << "hubei" << QRectF(114.20, 30.50, 0.20, 0.15);
        QTest::newRow("singapore") << "singapore" << QRectF(103.78, 1.29, 0.14, 0.09);
    }
    void realDataParity() {
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        QFETCH(QString, id);
        QFETCH(QRectF, area);
        QVERIFY(startProcess(published));
        const auto online = openRemote(id, kToken);
        QVERIFY(online);
        const QString file = published + "/" + id + "/data/map.sqlite";
        const auto c = area.center();
        const auto local = openLocal(file, {c.y() - 0.01, c.x() - 0.01, c.y() + 0.01, c.x() + 0.01, true});
        const auto a = local->openTiles(dir_->filePath("local-tiles"), 1.0), b = online->openTiles(dir_->filePath("online-tiles"), 1.0);
        QVector<double> fresh, routes, locals;
        const QString tileProblem = offThread([&]() -> QString {
            a->prepare(noCancel()); b->prepare(noCancel());
            for (int z : {8, 11, 13, 15, 17}) {
                const double n = std::ldexp(1., z);
                const auto p = ui::mapProject(c);
                const int x = int((p.x() / ui::kTileWorldMetres + .5) * n), y = int((.5 - p.y() / ui::kTileWorldMetres) * n);
                for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) for (bool dark : {false, true}) {
                    const ui::TileId t{z, x + dx, y + dy, dark, true};
                    const auto left = a->load(t, noCancel()).convertToFormat(QImage::Format_RGB32);
                    QElapsedTimer clock; clock.start();
                    const auto right = b->load(t, noCancel()).convertToFormat(QImage::Format_RGB32);
                    fresh.append(clock.nsecsElapsed() / 1e6);
                    if (left != right) return QStringLiteral("瓦片不同：%1/%2/%3 dark=%4").arg(z).arg(t.x).arg(t.y).arg(dark);
                }
            }
            return {};
        });
        QVERIFY2(tileProblem.isEmpty(), qPrintable(tileProblem));
        QRandomGenerator random(20261224);
        const int pairs = qEnvironmentVariableIntValue("P1_ROUTE_PAIRS") > 0 ? qEnvironmentVariableIntValue("P1_ROUTE_PAIRS") : 120;
        int same = 0, failedBoth = 0;
        QStringList problems;
        offThread([&] {
            for (int i = 0; i < pairs * 2; ++i) {
                const auto point = [&] { return QPointF(area.x() + random.generateDouble() * area.width(), area.y() + random.generateDouble() * area.height()); };
                const auto from = point();
                // 一半短途（约 3 公里内），一半跨越整个区域。
                const auto to = i % 4 < 2 ? from + QPointF((random.generateDouble() - .5) * .05, (random.generateDouble() - .5) * .05) : point();
                const bool driving = i % 2;
                QElapsedTimer clock; clock.start();
                double localMs = 0;
                auto waiting = QtConcurrent::run([&] { const auto r = plan(*local, from, to, driving, app::RouteAlgorithm::AStar); localMs = clock.nsecsElapsed() / 1e6; return r; });
                const auto there = plan(*online, from, to, driving);
                routes.append(clock.nsecsElapsed() / 1e6);
                const auto here = waiting.result();
                locals.append(localMs);
                const auto problem = difference(here, there);
                if (!problem.isEmpty()) problems.append(problem);
                else if (here.ok) ++same;
                else ++failedBoth;
            }
            return true;
        });
        const auto percentile = [](QVector<double> v, double p) { std::sort(v.begin(), v.end()); return v[std::min<int>(v.size() - 1, int(v.size() * p))]; };
        qInfo().noquote() << id << "底图" << fresh.size() << "张逐像素相同；首次加载中位" << percentile(fresh, .5) << "P95" << percentile(fresh, .95) << "ms";
        qInfo().noquote() << id << "路线" << pairs * 2 << "对：相同" << same << "，两边都没有路线" << failedBoth << "，不同" << problems.size()
                          << "；中位/P95：在线" << percentile(routes, .5) << "/" << percentile(routes, .95) << "ms，本地" << percentile(locals, .5) << "/" << percentile(locals, .95) << "ms";
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
        QVERIFY(same >= pairs);
    }
};

QTEST_MAIN(OnlineMapTests)
#include "OnlineMapTests.moc"
