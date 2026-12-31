// 文字指令：同样的话在线与离线逐条对比；接口规则；桌面窗口在两种地图上的完整过程；没有上传录音。
#include "OnlineTestSupport.h"

#include "app/MainWindow.h"
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "app/user/OfflinePage.h"
#include "app/user/UserDataService.h"
#include "app/voice/VoiceInterpreter.h"
#include "ui/common/MapFont.h"
#include "ui/common/Theme.h"
#include "ui/map/SimulatedDrive.h"
#ifdef P1_VOICE_AVAILABLE
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoiceService.h"
#endif

#include <QElapsedTimer>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRandomGenerator>

#include <cmath>
#include <thread>

using namespace p1;
using namespace p1::test;
using protocol::VoiceActionType;
using protocol::VoiceReply;

namespace {
QPointF cross(double row, double column) { return {std::round((114.30 + column * 0.00105) * 1e7) / 1e7, std::round((30.59 + row * 0.0009) * 1e7) / 1e7}; }
double metres(QPointF a, QPointF b) { return std::hypot((a.x() - b.x()) * 111195 * std::cos(a.y() * M_PI / 180), (a.y() - b.y()) * 111195); }
struct Example { QString text, intent; };
QVector<Example> examples() {
    QFile file(QStringLiteral(P1_VOICE_RESOURCES "/command-examples.json"));
    QVector<Example> all;
    if (file.open(QIODevice::ReadOnly))
        for (const auto& e : QJsonDocument::fromJson(file.readAll()).object()["examples"].toArray())
            if (!e.toObject()["text"].toString().isEmpty()) all.append({e.toObject()["text"].toString(), e.toObject()["intent"].toString()});
    return all;
}
}  // namespace

class OnlineVoiceTests : public QObject, private test::ServerFixture {
    Q_OBJECT
    // 开始一次在线导航并走几步，返回会话编号。
    QString navigate(QPointF a, QPointF b, int steps = 5) {
        const auto created = QJsonDocument::fromJson(send(port_, "POST", "/navigation/sessions", protocol::navigationStartBody({{}, {}, protocol::RouteQuery{"city", a, b, "driving"}})).body).object();
        const QString id = created["sessionId"].toString();
        const QByteArray base = "/navigation/sessions/" + id.toUtf8();
        for (int i = 1; i <= steps; ++i) {
            const QPointF p = a + (b - a) * (i * 10 / metres(a, b));
            send(port_, "POST", base + "/locations", protocol::locationUploadBody({true, {{i, 1798000000000 + i * 1000, p, 5., 10., {}}}}));
            send(port_, "GET", base + "/snapshot?waitMs=3000&positionSequence=" + QByteArray::number(i));
        }
        return id;
    }

private slots:
    void initTestCase() { QGuiApplication::setFont(ui::defaultFont()); }
    void init() { setUp(); }
    // 等后台把“停止”送到；服务端已经关闭时它会一直重试，不必等。
    void cleanup() { QThreadPool::globalInstance()->waitForDone(3000); tearDown(); }

    // 全部例句 × 各种状态：本地理解与服务端理解的结果逐字节相同。
    void sameAsOffline() {
        const QString file = importCity(cityOsm(40));
        QVERIFY(publish(file) && start());
        const auto local = openLocal(file);
        const auto online = openRemote();
        QVERIFY(online);
        const QString session = navigate(cross(1, 0), cross(1, 20));
        QVERIFY(session.size() > 20);
        QVector<QPair<QString, app::VoiceSituation>> situations;
        const auto add = [&](const char* name, std::function<void(app::VoiceSituation&)> f) { app::VoiceSituation s; s.viewCenter = cross(4, 4); f(s); situations.append({QString::fromUtf8(name), s}); };
        add("刚打开地图", [](auto&) {});
        add("只有起点", [](auto& s) { s.start = cross(2, 2); });
        add("只有当前位置", [](auto& s) { s.position = cross(3, 5); });
        add("只有终点", [](auto& s) { s.destination = cross(9, 9); });
        add("起终点都有，行车模式", [](auto& s) { s.start = cross(1, 1); s.destination = cross(9, 9); s.driving = true; });
        add("定位和起终点都有", [](auto& s) { s.position = cross(3, 5); s.start = cross(1, 1); s.destination = cross(9, 9); });
        add("导航中", [&](auto& s) { s.navigating = true; s.navigationHandle = session; s.position = cross(1, 0.5); s.start = cross(1, 0); s.destination = cross(1, 20); });
        int compared = 0, confirmed = 0, withPlaces = 0;
        QSet<QString> intents;
        QVector<double> delays;
        auto all = examples();
        all += {{"导航到测试停车场3", "navigateTo"}, {"终点设为测试加油站4", "setDestination"}, {"从测试停车场5出发", "setStart"}, {"测试停车场7在哪", "findNearby"},
                {"从测试停车场1到测试加油站4", "routeBetween"}, {"从这里去测试停车场9", "routeBetween"}, {"从测试亭车场1到测试加油占4", "routeBetween"}};
        for (const auto& [name, s] : situations) for (const auto& e : std::as_const(all)) {
            const auto a = protocol::voiceReplyBody(local->understand({e.text}, s, noCancel()));
            QElapsedTimer t; t.start();
            const auto reply = online->understand({e.text}, s, noCancel());
            delays += t.nsecsElapsed() / 1e6;
            const auto b = protocol::voiceReplyBody(reply);
            QVERIFY2(a == b, qPrintable(QStringLiteral("%1，“%2”\n离线 %3\n在线 %4").arg(name, e.text, QString::fromUtf8(a), QString::fromUtf8(b))));
            QCOMPARE(reply.intent, e.intent);
            QCOMPARE(reply.understood, !e.intent.isEmpty());
            QVERIFY2(reply.speech || !reply.actions.isEmpty(), qPrintable(e.text));  // 总有回答或操作
            QVERIFY(!reply.needsConfirmation || (!reply.actions.isEmpty() && reply.speechOnConfirm && reply.speech));
            if (!reply.understood) QVERIFY(reply.actions.isEmpty() && reply.speech);
            ++compared; confirmed += reply.needsConfirmation; withPlaces += !reply.candidates.isEmpty();
            if (!reply.intent.isEmpty()) intents.insert(reply.intent);
        }
        QCOMPARE(intents.size(), 25);
        QVERIFY2(confirmed >= 20 && withPlaces >= 50, qPrintable(QStringLiteral("%1 %2").arg(confirmed).arg(withPlaces)));
        std::sort(delays.begin(), delays.end());
        qInfo() << compared << "次对比全部相同，覆盖" << intents.size() << "种指令，其中需要确认" << confirmed << "次；在线耗时中位" << delays[delays.size() / 2] << "P95" << delays[int(delays.size() * .95)] << "ms";
    }

    // 真实数据（默认跳过）：启动真正的服务端程序，在市区随机位置说常用的话，逐字节比较并计时。
    void realPlaces_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QPointF>("centre");
        QTest::addColumn<QStringList>("said");
        const QStringList common{"导航到最近的加油站", "最近的停车场", "附近有没有厕所", "最近的医院", "去最近的地铁站", "最近的动物园", "我在哪", "清除路线", "重新规划路线", "行车模式", "今天天气不错"};
        QTest::newRow("hubei") << "hubei" << QPointF(114.305, 30.593) << common + QStringList{"导航到黄鹤楼", "终点设为武汉大学", "从武汉站出发", "中石化加油站在哪", "目的地是光谷广场"};
        QTest::newRow("singapore") << "singapore" << QPointF(103.850, 1.300) << common + QStringList{"导航到鱼尾狮", "终点设为国家博物馆", "带我去机场", "去最近的咖啡店", "植物园在哪"};
    }
    void realPlaces() {
        QFETCH(QString, id);
        QFETCH(QPointF, centre);
        QFETCH(QStringList, said);
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        QVERIFY(startProcess(published, {"--quiet", "--requests-per-second", "100000"}));
        const auto online = openRemote(id, kToken);
        QVERIFY(online);
        const data::ImportedDataset set(published + "/" + id + "/data/map.sqlite");
        const app::LocalMapSource local(set.summary(), app::NavigationWorkflow::buildNetwork(set.roads({centre.y() - 0.01, centre.x() - 0.01, centre.y() + 0.01, centre.x() + 0.01, true})), set.hasTrafficSignals());
        QRandomGenerator random(4);
        const auto near = [&] { return QPointF(std::round((centre.x() + (random.generateDouble() - .5) * .1) * 1e7) / 1e7, std::round((centre.y() + (random.generateDouble() - .5) * .08) * 1e7) / 1e7); };
        QVector<double> locals, onlines;
        int found = 0, compared = 0;
        QStringList samples;
        QElapsedTimer all; all.start();
        for (int round = 0; round < 12 && all.elapsed() < 50000; ++round) for (const auto& text : said) {
            app::VoiceSituation s;
            s.position = near(); s.start = s.position;
            if (round % 2) s.destination = near();
            QElapsedTimer t; t.start();
            const auto a = local.understand({text}, s, noCancel());
            locals += t.nsecsElapsed() / 1e6;
            t.restart();
            const auto b = online->understand({text}, s, noCancel());
            onlines += t.nsecsElapsed() / 1e6;
            QCOMPARE(protocol::voiceReplyBody(b), protocol::voiceReplyBody(a));
            found += !b.candidates.isEmpty();
            ++compared;
            if (round == 0 && b.speech) samples += b.speech->text;
        }
        const auto at = [](QVector<double> v, double p) { std::sort(v.begin(), v.end()); return v[int((v.size() - 1) * p)]; };
        qInfo().noquote() << id << compared << "次全部相同，其中找到地点" << found << "次；在线中位/P95/最慢" << at(onlines, .5) << "/" << at(onlines, .95) << "/" << at(onlines, 1)
                          << "ms，本地" << at(locals, .5) << "/" << at(locals, .95) << "/" << at(locals, 1) << "ms";
        qInfo().noquote() << samples.join(" | ");
    }

    // 什么时候要先确认。
    void confirmsReplacements() {
        const auto local = openLocal(importCity(cityOsm(20)));
        app::VoiceSituation s;
        s.start = cross(1, 1);
        const auto ask = [&](const char* text) { return local->understand({QString::fromUtf8(text)}, s, noCancel()); };
        auto r = ask("导航到测试加油站0");
        QVERIFY(!r.needsConfirmation && r.actions.size() == 2 && r.actions[0].type == VoiceActionType::SetDestination && r.actions[1].type == VoiceActionType::StartNavigation);
        s.destination = r.candidates[0].at;
        QVERIFY(!ask("导航到测试加油站0").needsConfirmation);  // 还是同一个地方
        r = ask("导航到最近的停车场");
        QVERIFY2(r.needsConfirmation && r.speech->text.contains(QStringLiteral("要把目的地改为这里吗")), protocol::voiceReplyBody(r));
        QCOMPARE(r.confirmationPrompt, QStringLiteral("要把目的地改为%1吗？").arg(r.candidates[0].name));
        QVERIFY(ask("终点设为测试停车场3").needsConfirmation);
        QVERIFY(ask("清除路线").needsConfirmation);
        QVERIFY(!ask("起点设为测试停车场3").needsConfirmation);
        s.navigating = true;
        r = ask("导航到测试停车场3");
        QVERIFY(r.needsConfirmation && r.actions.last().type == VoiceActionType::NavigationAction && r.actions.last().text == "reroute");
        QVERIFY(ask("起点设为测试停车场3").actions.isEmpty());
        QVERIFY(ask("清除路线").actions.isEmpty());
        s = {};
        QVERIFY(ask("清除路线").actions.isEmpty());
        // 没有起点但有定位：从当前位置出发。
        s.position = cross(3, 3);
        r = ask("导航到测试停车场3");
        QCOMPARE(r.actions.size(), 3);
        QCOMPARE(r.candidates[r.actions[1].candidateIndex].at, *s.position);
        // 收藏只在本机查；“最近的”不查收藏。
        const protocol::VoiceCandidate company{QStringLiteral("公司"), QStringLiteral("收藏"), cross(5, 5), {}};
        r = app::interpretVoiceCommand(app::parseVoiceCommand(QStringLiteral("导航到公司")), s, company);
        QCOMPARE(r.candidates[0].at, company.at);
        QVERIFY(app::mayNameFavorite(app::VoiceCommandKind::SetStart) && !app::mayNameFavorite(app::VoiceCommandKind::NavigateToNearby));
    }

    // 听错了怎么办：候选、读音、先问再做；在线与离线相同。
    void understandsMisheard() {
        const QString file = importCity(cityOsm(40));
        QVERIFY(publish(file) && start());
        const auto local = openLocal(file);
        const auto online = openRemote();
        QVERIFY(online);
        app::VoiceSituation s;
        s.position = cross(1, 1);
        const auto ask = [&](const QStringList& heard) {
            const auto a = local->understand(heard, s, noCancel()), b = online->understand(heard, s, noCancel());
            if (protocol::voiceReplyBody(a) != protocol::voiceReplyBody(b)) qWarning() << heard << protocol::voiceReplyBody(a) << protocol::voiceReplyBody(b);
            return protocol::voiceReplyBody(a) == protocol::voiceReplyBody(b) ? a : VoiceReply{};
        };
        // 第一个候选就说对了：直接做。
        auto r = ask({"导航到测试停车场3", "导航到测试停车场5"});
        QVERIFY2(!r.needsConfirmation && r.candidates.value(0).name == QStringLiteral("测试停车场3"), protocol::voiceReplyBody(r));
        // 读音相同、字不同：直接做。
        r = ask({"导航到侧试停车厂3"});
        QVERIFY2(!r.needsConfirmation && r.candidates.value(0).name.startsWith(QStringLiteral("测试停车场")), protocol::voiceReplyBody(r));
        // 只是读音接近，或来自后面的候选：先问，同意后才做。
        for (const auto& heard : {QStringList{"导航到测试停车站"}, QStringList{"导航到车市", "导航到测试停车场3"}, QStringList{"嗯嗯", "导航到测试停车场3"}}) {
            r = ask(heard);
            QVERIFY2(r.needsConfirmation && !r.actions.isEmpty() && r.confirmationPrompt.startsWith(QStringLiteral("你是说导航到测试停车场")) && r.speechOnConfirm, qPrintable(heard.join('/')));
        }
        r = ask({"起点设为车市", "起点设为测试加油站4"});
        QCOMPARE(r.confirmationPrompt, QStringLiteral("你是说把测试加油站4设为起点吗？"));
        // 听错的地名不再退回“最近的同类地点”；说“最近的”时才可以。
        QVERIFY(ask({"导航到先进停车场"}).actions.isEmpty());
        QCOMPARE(ask({"导航到最近的先进停车场"}).candidates.value(0).kindLabel, QStringLiteral("停车场"));
        // 前面的候选说的是地点时，后面的“停止导航”不算。
        QVERIFY(ask({"导航到不存在的地方", "停止导航"}).actions.isEmpty());
        QVERIFY(!ask({"不要停止导航", "停止导航"}).understood);
        // 两地之间
        r = ask({"从测试停车场1到测试加油站4"});
        QVERIFY(!r.needsConfirmation && r.actions.size() == 3 && r.candidates.size() == 2);
        QVERIFY(r.actions[0].type == VoiceActionType::SetStart && r.actions[1].type == VoiceActionType::SetDestination && r.actions[2].type == VoiceActionType::PlanRoute);
        QCOMPARE(ask({"从这里去测试停车场9"}).candidates.value(0).at, *s.position);
        s.destination = cross(9, 9);
        QVERIFY(ask({"从测试停车场1到测试加油站4"}).needsConfirmation);
        s.navigating = true;
        s.navigationHandle = navigate(cross(1, 0), cross(1, 20));
        QVERIFY(ask({"从测试停车场1到测试加油站4"}).actions.isEmpty());
    }

    // 附近的地点名称：两种地图相同，由近到远；参数检查。
    void placeNames() {
        const QString file = importCity(cityOsm(40));
        QVERIFY(publish(file) && start());
        const auto online = openRemote();
        QVERIFY(online);
        const auto names = online->placeNames(cross(3, 3), 3000, noCancel());
        QCOMPARE(names, openLocal(file)->placeNames(cross(3, 3), 3000, noCancel()));
        QCOMPARE(QSet<QString>(names.begin(), names.end()).size(), names.size());
        for (const QByteArray bad : {"", "{}", R"({"origin":{"latitude":30,"longitude":114}})", R"({"origin":{"latitude":30,"longitude":114},"limit":0})", R"({"origin":{"latitude":30,"longitude":114},"limit":3001})",
                 R"({"origin":{"latitude":30,"longitude":114},"limit":1.5})", R"({"origin":{"latitude":95,"longitude":114},"limit":5})"})
            QVERIFY2(send(port_, "POST", "/datasets/city/pois/names", bad).code() == "INVALID_REQUEST", bad);
        QCOMPARE(send(port_, "POST", "/datasets/nowhere/pois/names", protocol::placeNamesQueryBody(cross(1, 1), 5)).code(), QStringLiteral("DATASET_NOT_FOUND"));
        QCOMPARE(send(port_, "GET", "/datasets/city/pois/names").status, 405);
        QVERIFY(!logText().contains("30.59"));
    }

    // 参数检查、会话状态、令牌、日志，以及不接受音频。
    void apiRules() {
        QVERIFY(publish(importCity(cityOsm(30))) && start());
        const auto post = [&](const QByteArray& body, const QByteArray& type = "application/json") { return send(port_, "POST", "/voice/commands", body, type); };
        const auto ask = [&](const QString& text, const QString& session = {}, std::optional<QPointF> at = {}) {
            protocol::VoiceReply r;
            const auto reply = post(protocol::voiceQueryBody({text, "city", session, true, at, {}, {}, {}}));
            if (reply.status == 200) protocol::parseVoiceReply(reply.body, &r, nullptr);
            else r.intentName = reply.code();
            return r;
        };
        QCOMPARE(send(port_, "GET", "/voice/commands").status, 405);
        for (const QByteArray bad : {"", "[]", "{}", R"({"text":"放大"})", R"({"text":"","datasetId":"city"})", R"({"text":5,"datasetId":"city"})", R"({"text":"放大","datasetId":"city","mode":"fly"})",
                 R"({"text":"放大","datasetId":"city","position":{"latitude":95,"longitude":1}})", R"({"text":"放大","datasetId":"city","position":[1,2]})", R"({"text":"放大","datasetId":"city","sessionId":7})",
                 R"({"text":"放大","datasetId":"city","alternatives":"缩小"})", R"({"text":"放大","datasetId":"city","alternatives":[""]})", R"({"text":"放大","datasetId":"city","alternatives":["1","2","3","4","5","6","7","8","9","10","11"]})"})
            QVERIFY2(post(bad).code() == "INVALID_REQUEST", bad);
        QCOMPARE(post(protocol::voiceQueryBody({QString(201, QChar(0x597d)), "city", {}, false, {}, {}, {}, {}})).code(), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(post(protocol::voiceQueryBody({QString(200, QChar(0x597d)), "city", {}, false, {}, {}, {}, {}})).status, 200);
        QCOMPARE(post(protocol::voiceQueryBody({"放大", "nowhere", {}, false, {}, {}, {}, {}})).code(), QStringLiteral("DATASET_NOT_FOUND"));
        // 音频一律拒绝：类型不对，或超过请求大小上限。
        for (const char* type : {"audio/wav", "application/octet-stream", "multipart/form-data; boundary=x", "text/plain"}) QCOMPARE(post("RIFF....WAVEfmt ", type).code(), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(post(QByteArray(70 * 1024, 'x'), "application/json").code(), QStringLiteral("BODY_TOO_LARGE"));
        // 会话：没有给出位置时使用会话中的车辆位置和目的地。
        const QString session = navigate(cross(1, 0), cross(1, 20));
        auto r = ask(QStringLiteral("我在哪"), session);
        QVERIFY2(r.speech && r.speech->text.startsWith(QStringLiteral("你")), qPrintable(r.intentName));
        r = ask(QStringLiteral("导航到最近的停车场"), session);
        QVERIFY(r.needsConfirmation && r.actions.last().text == "reroute");
        QCOMPARE(ask(QStringLiteral("继续导航"), session).actions.size(), 0);
        QCOMPARE(ask(QStringLiteral("暂停导航"), session).actions.size(), 1);
        send(port_, "POST", "/navigation/sessions/" + session.toUtf8() + "/actions", protocol::navigationActionBody({{}, "pause", {}}));
        QCOMPARE(ask(QStringLiteral("继续导航"), session).actions.size(), 1);
        send(port_, "POST", "/navigation/sessions/" + session.toUtf8() + "/actions", protocol::navigationActionBody({{}, "stop", {}}));
        QCOMPARE(ask(QStringLiteral("暂停导航"), session).intentName, QStringLiteral("SESSION_ENDED"));
        QCOMPARE(ask(QStringLiteral("暂停导航"), "n_unknown").intentName, QStringLiteral("SESSION_NOT_FOUND"));
        // 并发
        std::vector<std::thread> threads;
        std::atomic_int good{0};
        for (int i = 0; i < 12; ++i) threads.emplace_back([&, i] {
            for (int k = 0; k < 10; ++k) {
                const auto one = ask(i % 2 ? QStringLiteral("导航到测试停车场%1").arg(1 + 2 * (k % 5)) : QStringLiteral("最近的加油站"), {}, cross(i, i));
                good += one.understood && one.candidates.size() == 2;
            }
        });
        for (auto& t : threads) t.join();
        QCOMPARE(int(good), 120);
        const auto log = logText();
        QVERIFY(log.contains("POST /voice/commands 200") && !log.contains("停车场") && !log.contains("加油站") && !log.contains("30.59") && !log.contains("114.3"));
        // 令牌
        server_.reset();
        QVERIFY(start([](server::MapServerOptions& o) { o.token = kToken; }));
        QCOMPARE(post(protocol::voiceQueryBody({"放大", "city", {}, false, {}, {}, {}, {}})).status, 401);
    }

#ifdef P1_VOICE_AVAILABLE
private:
    struct Desk {
        ui::Theme theme;
        app::MainWindow window;
        app::VoiceNavigationBridge* bridge;
        ui::SimulatedDrive* drive;
        QWidget *canvas, *question;
        QLabel* notice;
        static ui::Theme& applied(ui::Theme& theme) { theme.apply(*qApp); return theme; }
        explicit Desk(const QString& imports) : window(applied(theme), nullptr, imports) {
            window.resize(1280, 800);
            window.show();
            bridge = window.findChild<app::VoiceNavigationBridge*>("voiceNavigationBridge");
            drive = window.findChild<ui::SimulatedDrive*>("simulatedDrive");
            drive->setAutoTick(false);
            canvas = window.findChild<QWidget*>("mapRenderCanvas");
            question = window.findChild<QWidget*>("voiceConfirm");
            notice = window.findChild<QLabel*>("workspaceNotice");
            app::VoiceOptions o;
            o.ttsBackend = o.asrBackend = "none";
            window.findChild<app::VoiceService*>("voiceService")->setOptions(o);
        }
        app::NavigationWorkflow* flow() { return window.workflow(); }
        void say(const char* text) { bridge->handleRecognized(QString::fromUtf8(text)); }
        bool asked() const { return !question->isHidden(); }
        void second() {
            drive->tick(int(1000 / drive->speedMultiplier()));
            const auto want = drive->fixCount();
            const bool local = flow()->state().network != nullptr;
            (void)QTest::qWaitFor([&] {
                return drive->arrived() || (local ? flow()->navigationTaskCount() == 0 && !flow()->liveNavigation().preparing
                                                  : drive->snapshot() && drive->snapshot()->currentPosition->seq >= want);
            }, 1500);
        }
    };
    void openOnline(Desk& desk) {
        desk.window.setCurrentPage("offline");
        auto* page = desk.window.findChild<app::OfflinePage*>("offlinePage");
        QTRY_VERIFY(!page->busy());
        page->findChild<QLineEdit*>("offlineSourceInput")->setText(address());
        page->findChild<QLineEdit*>("offlineToken")->setText(QLatin1String(kToken));
        page->findChild<QPushButton*>("offlineCheckUpdates")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!page->busy(), 10000);
        page->findChild<QListWidget*>("offlineCandidateList")->setCurrentRow(0);
        page->findChild<QPushButton*>("offlineOpenOnline")->click();
        QTRY_VERIFY_WITH_TIMEOUT(desk.canvas->property("tilesComplete").toBool() && desk.canvas->property("realDataset").toBool(), 30000);
    }

private slots:
    // 同一段对话分别在本地地图和在线地图上进行，每一步的回答、起终点和确认条都相同。
    void sameConversationInTheWindow() {
        const QString file = importCity(cityOsm(40));
        QVERIFY(publish(file));
        QVERIFY(startProcess(data()));
        struct Step { QString said, notice; std::optional<QPointF> start, end; bool asked, navigating; int mode; };
        QVector<Step> runs[2];
        for (int online = 0; online < 2; ++online) {
            Desk desk(dir_->filePath(online ? "empty" : "imports"));
            if (online) { openOnline(desk); if (QTest::currentTestFailed()) return; }
            else {
                QSignalSpy done(desk.flow(), &app::NavigationWorkflow::completed);
                desk.flow()->load(data::ImportedDataset(file).summary(), 30.594, 114.304, 1);
                QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 10000);
            }
            desk.window.userData()->addFavorite(QStringLiteral("公司"), cross(1, 15));
            const auto navigating = [&] { return desk.drive->active() && !desk.drive->arrived(); };
            // waitNotice：回答是异步的，等到出现这段文字。
            const auto step = [&](const char* text, const char* waitNotice, const std::function<bool()>& until = {}) {
                desk.notice->clear();
                desk.say(text);
                const QString wanted = QString::fromUtf8(waitNotice);
                const bool heard = QTest::qWaitFor([&] { return desk.notice->text().contains(wanted) && (!until || until()); }, 10000);
                runs[online].append({QString::fromUtf8(text), desk.notice->text(), desk.flow()->startPoint(), desk.flow()->endPoint(), desk.asked(), navigating(), int(desk.flow()->routeMode())});
                if (!heard) qWarning() << (online ? "在线" : "离线") << text << "→" << desk.notice->text() << desk.canvas->property("mapNotice").toString();
                return heard;
            };
            const auto idle = [&] { return !desk.flow()->busy(); };
            QVERIFY(step("导航到最近的停车场", "请先设置起点"));
            QVERIFY(step("开始导航", "请先在地图上设置起点和终点"));
            QVERIFY(step("清除路线", "没有需要清除"));
            QVERIFY(step("今天天气不错", "没有听懂"));
            desk.flow()->setEndpoint(true, cross(2, 2));  // 两种地图打开时的视野中心不同，先给出相同的参照位置
            QVERIFY(step("起点设为测试加油站0", "已将测试加油站0设为起点"));
            QVERIFY(step("行车模式", "已切换到行车模式"));
            QVERIFY(step("最近的停车场", "正在规划路线", idle));
            QVERIFY(step("终点设为公司", "要把目的地改为这里吗"));  // 收藏
            QVERIFY(desk.asked());
            QVERIFY(step("取消", "已取消"));
            QVERIFY(!desk.asked());
            QVERIFY(step("导航到公司", "要把目的地改为这里吗"));
            QVERIFY(step("确定", "正在规划去公司的路线并开始导航", navigating));
            for (int i = 0; i < 8; ++i) desk.second();
            QVERIFY2(desk.drive->matchedPosition(), qPrintable(desk.drive->phase()));
            QVERIFY(step("起点设为测试停车场3", "导航中不能修改起点"));
            QVERIFY(step("清除路线", "导航中不能清除路线"));
            // 导航中换目的地：确认后从车辆现在的位置出发，而不是最初的起点。
            const auto vehicle = *desk.drive->matchedPosition();
            QVERIFY(metres(vehicle, *desk.flow()->startPoint()) > 20);
            QVERIFY(step("导航到测试停车场11", "要把目的地改为这里吗"));
            QVERIFY(navigating());
            desk.window.findChild<QPushButton*>("voiceConfirmYes")->click();
            QTRY_VERIFY_WITH_TIMEOUT(navigating() && idle(), 10000);
            QVERIFY(desk.notice->text().contains(QStringLiteral("测试停车场11")));
            QVERIFY2(metres(*desk.flow()->startPoint(), vehicle) < 15, qPrintable(QString::number(metres(*desk.flow()->startPoint(), vehicle))));
            for (int i = 0; i < 4; ++i) desk.second();
            // 固定指令
            desk.say("暂停导航");
            QVERIFY(desk.drive->paused());
            desk.say("继续导航");
            QVERIFY(!desk.drive->paused());
            QVERIFY(step("重新规划路线", "正在重新规划路线", [&] { return navigating() && idle(); }));
            for (int i = 0; i < 3; ++i) desk.second();
            QVERIFY(step("一般模式", "下次规划路线时生效"));
            if (const QString d = qEnvironmentVariable("P1_CAPTURE_DIR"); online && !d.isEmpty()) {
                QVERIFY(step("最近的加油站", "要把目的地改为这里吗"));
                QTest::qWait(400);
                desk.window.grab().save(d + "/voice-confirm.png");
                desk.say("取消");
            }
            desk.say("停止导航");
            QVERIFY(!desk.drive->active());
            QVERIFY(step("清除路线", "要清除起终点和路线吗"));
            QVERIFY(step("好的", "已清除起终点与路线"));
            QVERIFY(!desk.flow()->startPoint() && !desk.flow()->endPoint());
        }
        const int n = std::min(runs[0].size(), runs[1].size());
        for (int i = 0; i < n; ++i) {
            const auto &a = runs[0][i], &b = runs[1][i];
            if (qEnvironmentVariableIsSet("P1_CAPTURE_DIR") && a.said != b.said) break;  // 截图多说了一句
            QCOMPARE(b.said, a.said);
            QCOMPARE(b.notice, a.notice);
            QCOMPARE(b.asked, a.asked);
            QCOMPARE(b.navigating, a.navigating);
            QCOMPARE(b.mode, a.mode);
            for (const auto& [p, q] : {std::pair{a.start, b.start}, {a.end, b.end}}) QVERIFY2(p.has_value() == q.has_value() && (!p || metres(*p, *q) < 3), qPrintable(a.said));
        }
        qInfo() << n << "步对话在两种地图上相同";
    }

    // 断网：固定指令照常执行，其余说明原因；收藏名不发给服务端。
    void worksWithoutNetwork() {
        QVERIFY(publish(importCity(cityOsm(40))));
        QVERIFY(startProcess(data()));
        Relay relay(port_);
        port_ = relay.serverPort();
        Desk desk(dir_->filePath("empty"));
        openOnline(desk);
        if (QTest::currentTestFailed()) return;
        desk.window.userData()->addFavorite(QStringLiteral("秘密基地"), cross(1, 15));
        desk.flow()->setRouteMode(app::RouteMode::Driving);
        desk.flow()->setEndpoint(true, cross(1, 1));
        desk.say("导航到秘密基地");
        QTRY_VERIFY_WITH_TIMEOUT(desk.drive->active(), 10000);
        for (int i = 0; i < 6; ++i) desk.second();
        QVERIFY2(desk.drive->matchedPosition(), qPrintable(desk.drive->phase()));
        QVERIFY(!relay.sent.contains(QStringLiteral("秘密基地").toUtf8()) && !relay.sent.contains("/voice/commands"));

        relay.cut();
        desk.say("夜间模式");
        QVERIFY(desk.theme.isDark());
        desk.say("暂停导航");
        QVERIFY(desk.drive->paused());
        desk.say("继续导航");
        QVERIFY(!desk.drive->paused());
        desk.say("关闭语音播报");
        QVERIFY(!desk.bridge->guidanceEnabled());
        desk.say("打开语音播报");
        const auto zoom = desk.canvas->property("scaleMetres");
        desk.say("放大");
        desk.say("把这里收藏为路口");
        QVERIFY(desk.window.userData()->findFavorite(QStringLiteral("路口")));
        desk.say("最近的停车场");
        QTRY_VERIFY2_WITH_TIMEOUT(desk.notice->text().startsWith(QStringLiteral("无法处理这条指令")), qPrintable(desk.notice->text()), 10000);
        QVERIFY(desk.drive->active() && desk.flow()->endPoint() == cross(1, 15));
        // 断网时停止：本机立即停止，恢复后补送给服务端。
        QTRY_VERIFY_WITH_TIMEOUT(desk.drive->phase().contains(QStringLiteral("正在重连")), 5000);
        desk.say("停止导航");
        QVERIFY(!desk.drive->active());
        QVERIFY2(desk.canvas->property("mapNotice").toString().contains(QStringLiteral("暂时联系不上服务器")), qPrintable(desk.canvas->property("mapNotice").toString()));
        relay.restore();
        relay.sent.clear();
        QTRY_VERIFY_WITH_TIMEOUT(relay.sent.contains("\"action\":\"stop\""), 12000);
        // 恢复后可以继续用
        desk.say("最近的停车场");
        QTRY_VERIFY_WITH_TIMEOUT(desk.asked(), 10000);
        Q_UNUSED(zoom);
    }

    // 真正的语音：Piper 合成 → 当作麦克风输入 → 本机识别 → 只把文字发给服务端。
    // 记录客户端发出的全部字节，确认其中没有音频。
    void onlyTextIsUploaded() {
        const auto synth = [&](const QString& text, const QString& name) {
            app::VoiceService s;
            app::VoiceOptions o;
            o.ttsBackend = "piper"; o.asrBackend = "none"; o.outputWavPath = dir_->filePath(name);
            s.setOptions(o);
            QSignalSpy done(&s, &app::VoiceService::speakFinished);
            s.speak(text);
            return done.wait(60000) ? o.outputWavPath : QString();
        };
        const QString nearest = synth(QStringLiteral("最近的停车场"), "nearest.wav"), yes = synth(QStringLiteral("确认"), "yes.wav");
        QVERIFY(!nearest.isEmpty() && !yes.isEmpty());
        QVERIFY(publish(importCity(cityOsm(40))));
        QVERIFY(startProcess(data()));
        Relay relay(port_);
        port_ = relay.serverPort();
        Desk desk(dir_->filePath("empty"));
        openOnline(desk);
        if (QTest::currentTestFailed()) return;
        desk.flow()->setEndpoint(true, cross(2, 2));
        desk.flow()->setEndpoint(false, cross(9, 9));
        auto* voice = desk.window.findChild<app::VoiceService*>("voiceService");
        voice->setMicrophoneConsent(true);
        auto* button = desk.window.findChild<QPushButton*>("voiceControlButton");
        const auto speak = [&](const QString& wav) {
            app::VoiceOptions o;
            o.ttsBackend = "none"; o.asrBackend = "sherpa-onnx"; o.inputWavPath = wav;
            voice->restart(o);
            QString text;
            bool ended = false;
            const auto a = connect(voice, &app::VoiceService::listenResult, this, [&](std::uint64_t, const QString& t) { text = t; ended = true; });
            const auto b = connect(voice, &app::VoiceService::errorOccurred, this, [&](std::uint64_t id, int code, const QString& why) { qWarning() << "语音错误" << id << code << why; ended = ended || id != 0; });
            button->click();
            if (!QTest::qWaitFor([&] { return ended; }, 20000)) qWarning() << "没有识别结果：" << QFileInfo(wav).fileName() << QFileInfo(wav).size() << "字节，正在聆听" << voice->listening() << "，识别引擎就绪" << voice->asrReady() << desk.canvas->property("mapNotice").toString();
            disconnect(a);
            disconnect(b);
            return text;
        };
        QTRY_VERIFY_WITH_TIMEOUT(desk.canvas->property("tilesComplete").toBool(), 20000);
        relay.sent.clear();
        const QString first = speak(nearest);
        QTRY_VERIFY2_WITH_TIMEOUT(desk.asked(), qPrintable(first + " / " + desk.notice->text()), 20000);
        const auto old = desk.flow()->endPoint();
        const QByteArray captured = relay.sent;
        QString second = speak(yes);
        // 合成语音每次略有不同，偶尔会听错；听不懂时问题还在，再说一遍即可。
        for (int i = 0; i < 2 && app::parseVoiceAnswer(second) == app::VoiceAnswer::None; ++i) {
            QVERIFY(desk.asked() && desk.flow()->endPoint() == old);
            second = speak(synth(QStringLiteral("确认"), "again.wav"));
        }
        QVERIFY2(app::parseVoiceAnswer(second) == app::VoiceAnswer::Yes, qPrintable(second));
        QVERIFY(!desk.asked() && desk.flow()->endPoint() != old);
        QTRY_VERIFY_WITH_TIMEOUT(!desk.flow()->busy(), 10000);

        // 逐个请求检查：只有 GET，或 JSON 正文；文字指令只有一次，内容就是识别出的文字。
        int posts = 0, commands = 0;
        for (qsizetype at = 0; at < relay.sent.size();) {
            const auto end = relay.sent.indexOf("\r\n\r\n", at);
            QVERIFY(end > at);
            const QByteArray head = relay.sent.mid(at, end - at);
            const auto length = QRegularExpression("content-length: *(\\d+)", QRegularExpression::CaseInsensitiveOption).match(QString::fromLatin1(head)).captured(1).toInt();
            const QByteArray body = relay.sent.mid(end + 4, length);
            at = end + 4 + length;
            if (head.startsWith("GET ")) { QCOMPARE(length, 0); continue; }
            QVERIFY(head.startsWith("POST ") && head.toLower().contains("content-type: application/json"));
            QJsonParseError error;
            const auto json = QJsonDocument::fromJson(body, &error).object();
            QVERIFY(error.error == QJsonParseError::NoError);
            QVERIFY(length < 2000);
            ++posts;
            if (head.contains("/voice/commands")) { ++commands; QCOMPARE(json["text"].toString(), first); QCOMPARE(json.keys(), (QStringList{"alternatives", "datasetId", "destination", "mode", "position", "sessionId", "start", "text", "viewCenter"})); }
        }
        QCOMPARE(commands, 1);  // “确认”在本机处理，不上传
        for (const char* mark : {"RIFF", "WAVE", "audio/", "OggS"}) QVERIFY(!relay.sent.contains(mark));
        const qint64 audio = QFileInfo(nearest).size() + QFileInfo(yes).size();
        QVERIFY(relay.sent.size() < audio / 4);
        qInfo() << "识别为" << first << "/" << second << "；录音" << audio << "字节，客户端共发出" << relay.sent.size() << "字节，其中 POST" << posts << "次，文字指令" << commands << "次；提问前" << captured.size() << "字节";
    }
#endif

private:
    static std::shared_ptr<app::LocalMapSource> openLocal(const QString& file) {
        const data::ImportedDataset set(file);
        return std::make_shared<app::LocalMapSource>(set.summary(), app::NavigationWorkflow::buildNetwork(set.roads({30.590, 114.300, 30.600, 114.310, true})), set.hasTrafficSignals());
    }
};

QTEST_MAIN(OnlineVoiceTests)
#include "OnlineVoiceTests.moc"
