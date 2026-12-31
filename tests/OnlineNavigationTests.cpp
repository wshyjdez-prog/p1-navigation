// 在线导航会话：与离线导航逐步对比、偏航重算、断线重连、多会话隔离、停止与清理；桌面窗口全流程。
#include "OnlineTestSupport.h"

#include "app/MainWindow.h"
#include "app/MapDataSource.h"
#include "app/NavigationRun.h"
#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "app/guidance/RouteGuidance.h"
#include "app/user/OnlinePage.h"
#include "remote/RemoteNavigationRun.h"
#include "server/DatasetCatalog.h"
#include "ui/common/MapFont.h"
#include "ui/common/Theme.h"
#include "ui/map/SimulatedDrive.h"

#include <QElapsedTimer>
#include <QLineEdit>
#include <QListWidget>
#include <QOpenGLWidget>
#include <QPainter>
#include <QPushButton>
#include <QRandomGenerator>

#include <array>
#include <cmath>
#include <functional>
#include <thread>

using namespace p1;
using namespace p1::test;
using protocol::NavigationNotice;
using protocol::NavigationState;

namespace {
constexpr double kRow = 0.0009, kColumn = 0.00105;  // cityOsm 的格距，约 100 米
QPointF cross(double row, double column) { return {114.30 + column * kColumn, 30.59 + row * kRow}; }
double metres(QPointF a, QPointF b) { return std::hypot((a.x() - b.x()) * 111195 * std::cos(a.y() * M_PI / 180), (a.y() - b.y()) * 111195); }

// 沿折线行驶：每次 next() 前进 step 米；换路线后从离当前位置最近的地方继续。
class Driver {
public:
    explicit Driver(QVector<QPointF> line, double step = 10) : line_(std::move(line)), at_(line_.first()), step_(step) {}
    QPointF position() const { return at_; }
    bool finished() const { return index_ + 1 >= line_.size(); }
    QPointF next() {
        for (double left = step_; !finished();) {
            const double d = metres(at_, line_[index_ + 1]);
            if (d > left) { at_ += (line_[index_ + 1] - at_) * (left / d); return at_; }
            left -= d;
            at_ = line_[++index_];
        }
        return at_;
    }
    void follow(const QVector<QPointF>& line) {
        line_ = line;
        double best = 1e18;
        QPointF hit = line.first();
        for (int i = 0; i + 1 < line.size(); ++i) {
            const QPointF d = line[i + 1] - line[i];
            const double t = std::clamp(QPointF::dotProduct(at_ - line[i], d) / std::max(1e-18, QPointF::dotProduct(d, d)), 0., 1.);
            const QPointF p = line[i] + d * t;
            if (metres(at_, p) < best) { best = metres(at_, p); hit = p; index_ = i; }
        }
        at_ = hit;
    }
private:
    QVector<QPointF> line_;
    QPointF at_;
    double step_;
    int index_ = 0;
};

class Feed final : public contracts::LocationSource {
public:
    contracts::SourceKind type = contracts::SourceKind::Mock;
    std::uint64_t seq = 0;
    qint64 time = 1798000000000;
    void start() override { status_ = contracts::LocationStatus::Active; }
    void stop() override { status_ = contracts::LocationStatus::Stopped; }
    contracts::LocationStatus status() const override { return status_; }
    contracts::SourceKind kind() const override { return type; }
    std::uint64_t sessionId() const override { return 1; }
    void publish(QPointF p, double speed = 10) {
        contracts::PositionSample s;
        s.coordinate = {contracts::CoordinateSystem::WGS84, p.y(), p.x(), {}};
        s.seq = ++seq; s.timestampMs = time += 1000; s.sessionId = 1; s.source = type;
        s.horizontalAccuracyM = 5; s.speedMps = speed;
        emit positionUpdated(s);
    }
private:
    contracts::LocationStatus status_ = contracts::LocationStatus::Idle;
};

// 直接按接口文档操作一个会话。
struct Client {
    explicit Client(const QString& address, const QByteArray& token = {}) : api(remote::ApiClient::create(address, token, nullptr)) {}
    std::shared_ptr<remote::ApiClient> api;
    QString id;
    qint64 sequence = 0, time = 1798000000000, after = 0;
    NavigationState state;
    QVector<NavigationNotice> events;

    QByteArray call(const QString& path, const QByteArray& body = {}, const QUrlQuery& query = {}, int timeoutMs = 30000) const {
        remote::ApiClient::Call c;
        c.path = path; c.jsonBody = body; c.query = query; c.timeoutMs = timeoutMs; c.maxBytes = 32 << 20;
        return api->request(c, nullptr);
    }
    QString path(const char* what) const { return QStringLiteral("/navigation/sessions/%1/%2").arg(id, QLatin1String(what)); }
    void create(const protocol::NavigationStart& start) {
        state = {};
        if (!protocol::parseNavigationCreated(call(QStringLiteral("/navigation/sessions"), protocol::navigationStartBody(start)), &state, nullptr)) throw std::runtime_error("created");
        id = state.sessionId;
    }
    protocol::LocationReceipt upload(QVector<protocol::LocationSample> samples, bool simulated = true) {
        protocol::LocationReceipt r;
        protocol::parseLocationReceipt(call(path("locations"), protocol::locationUploadBody({simulated, std::move(samples)})), &r, nullptr);
        return r;
    }
    const NavigationState& snapshot(qint64 wanted = 0, int waitMs = 0, int known = 0) {
        QUrlQuery q;
        q.addQueryItem("positionSequence", QString::number(wanted)); q.addQueryItem("waitMs", QString::number(waitMs)); q.addQueryItem("knownRouteRevision", QString::number(known));
        state = {};
        QString problem;
        if (!protocol::parseNavigationState(call(path("snapshot"), {}, q), &state, &problem)) throw std::runtime_error(problem.toStdString());
        return state;
    }
    // 上传一个点并等它匹配完；重算在进行时也等它结束。
    const NavigationState& feed(QPointF p, double speed = 10) {
        upload({{++sequence, time += 1000, p, 5., speed, {}}});
        snapshot(sequence, 3000);
        for (int i = 0; i < 2000 && state.status != "arrived" && !state.paused && (state.processedSequence < sequence || state.rerouting); ++i) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); snapshot(); }
        return state;
    }
    protocol::NavigationNotices poll(int waitMs = 0) {
        QUrlQuery q;
        q.addQueryItem("after", QString::number(after)); q.addQueryItem("waitMs", QString::number(waitMs));
        protocol::NavigationNotices n;
        if (!protocol::parseNavigationNotices(call(path("events"), {}, q, waitMs + 10000), &n, nullptr)) throw std::runtime_error("events");
        events += n.events;
        after = std::max(after, n.lastSequence);
        return n;
    }
    protocol::NavigationActionResult act(const QString& action, std::optional<QPointF> destination = {}, const QString& key = {}) {
        protocol::NavigationActionResult r;
        protocol::parseNavigationActionResult(call(path("actions"), protocol::navigationActionBody({key, action, destination})), &r, nullptr);
        return r;
    }
    QStringList spoken() const { QStringList t; for (const auto& e : events) if (e.type == "announcement") t += e.text; return t; }
    QStringList types() const { QStringList t; for (const auto& e : events) if (e.type != "announcement") t += e.type; return t; }
};
QString failure(const std::function<void()>& f) {
    try { f(); } catch (const remote::RemoteError& e) { return e.code.isEmpty() ? QStringLiteral("网络：") + e.what() : e.code; } catch (const std::exception& e) { return QString::fromUtf8(e.what()); }
    return {};
}
// 与 qWaitFor 相同，但不会每次多等 10 毫秒：轨迹有几百步。
bool settle(const std::function<bool()>& done, int timeoutMs) {
    QElapsedTimer t; t.start();
    while (!done() && t.elapsed() < timeoutMs) QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents | QEventLoop::AllEvents, 2);
    return done();
}
// 每条路标注车道数和行驶方向上的车道标线。
QByteArray cityWithLanes() {
    return cityOsm(40).replace("<tag k=\"maxspeed\" v=\"40\"/>", "<tag k=\"maxspeed\" v=\"40\"/><tag k=\"lanes\" v=\"5\"/><tag k=\"turn:lanes:forward\" v=\"left|through;right|\"/>");
}
// 道路、车道、限速和转弯；返回第一处不同。里程在接口中保留 0.1 米。
QString difference(const app::guidance::RouteGuidance& a, const app::guidance::RouteGuidance& b) {
    const auto same = [](double x, double y) { return std::abs(x - y) < 0.2; };
    if (a.vertexM.size() != b.vertexM.size() || !same(a.totalM, b.totalM)) return QStringLiteral("总长 %1 / %2").arg(a.totalM).arg(b.totalM);
    for (int i = 0; i < a.vertexM.size(); ++i) if (!same(a.vertexM[i], b.vertexM[i])) return QStringLiteral("第 %1 点的里程").arg(i);
    if (a.roads.size() != b.roads.size()) return QStringLiteral("道路 %1 / %2 段").arg(a.roads.size()).arg(b.roads.size());
    for (int i = 0; i < a.roads.size(); ++i) {
        const auto &x = a.roads[i], &y = b.roads[i];
        if (!same(x.fromM, y.fromM) || !same(x.toM, y.toM) || x.name != y.name || x.lanes != y.lanes || x.turnLanes != y.turnLanes) return QStringLiteral("第 %1 段道路：%2 / %3").arg(i).arg(x.name, y.name);
    }
    if (a.speedLimits.size() != b.speedLimits.size() || a.maneuvers.size() != b.maneuvers.size()) return QStringLiteral("限速或转弯数量不同");
    for (int i = 0; i < a.speedLimits.size(); ++i) {
        const auto &x = a.speedLimits[i], &y = b.speedLimits[i];
        if (!same(x.fromM, y.fromM) || !same(x.toM, y.toM) || x.kmh != y.kmh) return QStringLiteral("第 %1 段限速").arg(i);
    }
    for (int i = 0; i < a.maneuvers.size(); ++i)
        if (!same(a.maneuvers[i].atM, b.maneuvers[i].atM) || a.maneuvers[i].kind != b.maneuvers[i].kind || a.maneuvers[i].roadName != b.maneuvers[i].roadName) return QStringLiteral("第 %1 个转弯").arg(i);
    return {};
}
protocol::NavigationStart from(QPointF a, QPointF b, bool driving = true, const QString& key = {}) { return {key, {}, protocol::RouteQuery{QStringLiteral("city"), a, b, driving ? "driving" : "general"}}; }

}  // namespace

class OnlineNavigationTests : public QObject, private test::ServerFixture {
    Q_OBJECT
    bool startCity(const server::SessionLimits& limits = {}) {
        return publish(importCity(cityOsm(40))) && start([&](server::MapServerOptions& o) { o.sessions = limits; });
    }
    int activeSessions() { return QJsonDocument::fromJson(send(port_, "GET", "/health").body).object()["sessions"].toObject()["active"].toInt(); }

private slots:
    void initTestCase() { QGuiApplication::setFont(ui::defaultFont()); }
    void init() { setUp(); }
    // 等后台把“停止”送到；服务端已经关闭时它会一直重试，不必等。
    void cleanup() { QThreadPool::globalInstance()->waitForDone(3000); tearDown(); }

    // 同一条轨迹（直行 → 拐错路 → 沿新路线到达）交给离线导航和服务端会话，逐步比较。
    void sameAsOffline() {
        const QString file = importCity(cityOsm(40));
        QVERIFY(publish(file) && start());
        const QPointF a = cross(1, 0), b = cross(1, 20);

        // 离线
        app::NavigationWorkflow flow;
        const auto entry = data::ImportedDataset(file).summary();
        flow.openRoute(app::planRoute(entry, nullptr, {a, b, app::RouteMode::Driving, app::RouteAlgorithm::AStar, {}}, noCancel()));
        Feed feed;
        app::LocalNavigationRun run(&flow);
        QStringList spoken;
        connect(&run, &app::NavigationRun::announcement, this, [&](const QString& t) { spoken += t; });
        QVERIFY(run.start(&feed));
        feed.start();
        struct Step { QPointF at; double off, left; int route; bool arrived; };
        QVector<Step> local, online;
        int revision = 1;
        connect(&run, &app::NavigationRun::routeReplaced, this, [&] { ++revision; });

        Client client(address());
        client.create(from(a, b));
        QCOMPARE(client.state.route->polyline.size(), run.route().size());

        // 走到第 6 个路口后向北拐错，直到换了路线，再沿新路线走完。
        const QVector<QPointF> wrong{cross(1, 0), cross(1, 7), cross(9, 7)};
        Driver truth(wrong);
        for (int i = 0; i < 600 && !run.arrived(); ++i) {
            const QPointF p = truth.next();
            const int before = revision;
            feed.publish(p);
            QVERIFY2(settle([&] { const auto live = run.activity(); return run.arrived() || (flow.navigationTaskCount() == 0 && !live.rerouting && !live.preparing); }, 5000), qPrintable(flow.status()));
            const auto& s = client.feed(p);
            if (i == 0) { QVERIFY(!run.matched() && !s.position); continue; }  // 一个点还不能匹配
            local.append({run.snapshot()->currentPosition ? *run.matched() : QPointF(), run.distanceToRouteM().value_or(-1), run.snapshot()->remainingDistanceM.value_or(-1), revision, run.arrived()});
            QVERIFY(s.position);
            online.append({s.position->at, s.distanceToRouteMeters.value_or(-1), s.remainingDistanceMeters.value_or(-1), s.routeRevision, s.status == "arrived"});
            const auto &x = local.last(), &y = online.last();
            QVERIFY2(metres(x.at, y.at) < 0.05 && std::abs(x.off - y.off) < 0.11 && std::abs(x.left - y.left) < 0.11 && x.route == y.route && x.arrived == y.arrived,
                     qPrintable(QStringLiteral("第 %1 步：%2 / %3 米，剩余 %4 / %5，路线 %6 / %7").arg(i).arg(x.off).arg(y.off).arg(x.left).arg(y.left).arg(x.route).arg(y.route)));
            if (revision != before) {
                truth.follow(run.route());
                const auto replaced = client.snapshot(0, 0, before).route;
                QVERIFY(replaced);
                QCOMPARE(replaced->polyline.size(), run.route().size());
                for (int k = 0; k < run.route().size(); ++k) QVERIFY(metres(replaced->polyline[k], run.route()[k]) < 0.05);
                QVERIFY(!client.snapshot(0, 0, revision).route);  // 已经有了就不再附上
            }
            client.poll();
        }
        QVERIFY(run.arrived());
        QVERIFY2(revision >= 2, "应该至少重算一次");
        client.poll();
        QCOMPARE(client.spoken(), spoken);
        QVERIFY(spoken.first().startsWith(QStringLiteral("开始导航")) && spoken.contains(QStringLiteral("您已偏离路线，正在重新规划")));
        QCOMPARE(spoken.last(), QStringLiteral("您已到达目的地，本次导航结束"));
        const auto types = client.types();
        QCOMPARE(types.first(), QStringLiteral("sessionStarted"));
        QVERIFY(types.indexOf("offRoute") > 0 && types.indexOf("offRoute") < types.indexOf("rerouting") && types.indexOf("rerouting") < types.indexOf("routeUpdated"));
        QCOMPARE(types.last(), QStringLiteral("arrived"));
        for (int i = 0; i < client.events.size(); ++i) QCOMPARE(client.events[i].sequence, qint64(i + 1));
        qInfo() << local.size() << "步逐步相同，路线版本" << revision << "，播报" << spoken.size() << "条";
    }

    // 道路名、车道、限速和转弯与离线相同：规划后、导航一开始和重算后都有。
    void roadsAndLanes() {
        const QString file = importCity(cityWithLanes());
        QVERIFY(publish(file) && start());
        const auto map = openRemote();
        QVERIFY(map);
        const auto entry = data::ImportedDataset(file).summary();
        const auto local = [&](QPointF a, QPointF b, app::RouteMode mode) {
            const auto r = app::planRoute(entry, nullptr, {a, b, mode, app::RouteAlgorithm::AStar, {}}, noCancel());
            return app::guidance::buildRouteGuidance(r.network.get(), r.route, mode);
        };
        for (const auto mode : {app::RouteMode::Driving, app::RouteMode::Fastest}) {
            const auto here = local(cross(1, 0), cross(12, 16), mode);
            const auto there = offThread([&] { return map->describe(map->planRoute({cross(1, 0), cross(12, 16), mode, {}, {}}, noCancel())); });
            const auto problem = difference(here, there);
            QVERIFY2(problem.isEmpty(), qPrintable(problem));
            QVERIFY(std::any_of(there.roads.cbegin(), there.roads.cend(), [](const auto& r) { return r.lanes == 5 && r.turnLanes == QStringList({"left", "through;right", ""}); }));
        }

        app::NavigationWorkflow flow;
        flow.openMap(map);
        flow.setRouteMode(app::RouteMode::Driving);
        flow.plan(cross(1, 0), cross(1, 20));
        QTRY_VERIFY2_WITH_TIMEOUT(!flow.busy() && flow.lastResult().ok, qPrintable(flow.status()), 10000);
        Feed feed;
        feed.start();
        const auto run = map->createNavigation(&flow);
        QVERIFY(run->start(&feed));
        QVERIFY(difference(local(cross(1, 0), cross(1, 20), app::RouteMode::Driving), run->guidance()).isEmpty());  // 会话还没建好就已经有了
        int replaced = 0;
        connect(run.get(), &app::NavigationRun::routeReplaced, this, [&] { ++replaced; });
        Driver truth({cross(1, 0), cross(1, 7), cross(9, 7)});  // 第 7 个路口拐错
        for (int i = 0; i < 300 && !replaced; ++i) {
            feed.publish(truth.next());
            settle([&] { return replaced || run->matchedSeq() >= feed.seq; }, run->matched() ? 3000 : 100);
        }
        QVERIFY(replaced > 0);
        const auto& after = run->guidance();
        double covered = 0;
        for (const auto& r : after.roads) { QVERIFY(!r.name.isEmpty() && std::abs(r.fromM - covered) < 0.2); covered = r.toM; }
        QVERIFY(std::abs(covered - after.totalM) < 0.2);
        QCOMPARE(after.roads.last().name, QStringLiteral("东西1路"));
        QCOMPARE(after.vertexM.size(), run->route().size());
        QVERIFY(std::any_of(after.roads.cbegin(), after.roads.cend(), [](const auto& r) { return r.lanes == 5 && r.turnLanes.size() == 3; }));
        run->stop();
        QVERIFY(run->guidance().roads.isEmpty());
    }

    // 参数检查、重复请求、暂停与继续、停止之后不再有事件。
    void sessionRules() {
        QVERIFY(startCity());
        const auto post = [&](const QByteArray& path, const QByteArray& body) { return send(port_, "POST", path, body); };
        // 创建
        QCOMPARE(post("/navigation/sessions", "{}").code(), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(post("/navigation/sessions", R"({"routeId":"r_unknown"})").code(), QStringLiteral("ROUTE_EXPIRED"));
        QCOMPARE(post("/navigation/sessions", R"({"clientRequestId":"有 空格","routeId":"r_x"})").code(), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(post("/navigation/sessions", protocol::navigationStartBody(from(cross(1, 0), {114.9, 30.9}))).code(), QStringLiteral("NO_ROAD_NEARBY"));
        QCOMPARE(send(port_, "GET", "/navigation/sessions").status, 405);
        QCOMPARE(send(port_, "GET", "/navigation/sessions/n_none/snapshot").code(), QStringLiteral("SESSION_NOT_FOUND"));
        QCOMPARE(send(port_, "GET", "/navigation/sessions/n_none/other").code(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(activeSessions(), 0);

        // 用规划接口返回的 routeId 创建；快照不重复附上路线。
        const auto planned = QJsonDocument::fromJson(post("/routes", protocol::routeQueryBody({"city", cross(1, 0), cross(1, 20), "driving"})).body).object();
        const QString routeId = planned["routeId"].toString();
        QVERIFY(routeId.size() > 20 && planned["expiresAtMs"].toDouble() > QDateTime::currentMSecsSinceEpoch() + 9 * 60000);
        Client c(address());
        c.create({"request-0001", routeId, {}});
        QVERIFY(!c.state.route && c.state.status == "navigating" && c.id.size() > 20);
        // 重试得到同一个会话，并发重试也一样。
        QVector<QString> ids(6);
        std::vector<std::thread> many;
        for (int i = 0; i < ids.size(); ++i) many.emplace_back([&, i] { Client other(address()); other.create(from(cross(2, 0), cross(2, 15), true, i < 3 ? "request-0001" : "request-0002")); ids[i] = other.id; });
        for (auto& t : many) t.join();
        QCOMPARE(ids[0], c.id); QCOMPARE(ids[1], c.id); QCOMPARE(ids[2], c.id);
        QVERIFY(ids[3] != c.id && ids[3] == ids[4] && ids[4] == ids[5]);
        QCOMPARE(activeSessions(), 2);

        // 定位参数
        const QByteArray base = "/navigation/sessions/" + c.id.toUtf8();
        for (const QByteArray bad : {R"({"source":"gps","samples":[]})", R"({"source":"other","samples":[{"sequence":1,"timestampMs":1,"latitude":1,"longitude":1}]})",
                 R"({"source":"gps","samples":[{"sequence":0,"timestampMs":1,"latitude":1,"longitude":1}]})", R"({"source":"gps","samples":[{"sequence":1,"timestampMs":1,"latitude":91,"longitude":1}]})",
                 R"({"source":"gps","samples":[{"sequence":1,"timestampMs":1,"latitude":1,"longitude":1,"speedMps":-1}]})", R"({"source":"gps","samples":[{"sequence":1.5,"timestampMs":1,"latitude":1,"longitude":1}]})", "[]", "x"})
            QCOMPARE(post(base + "/locations", bad).code(), QStringLiteral("INVALID_REQUEST"));
        QVector<protocol::LocationSample> tooMany;
        for (int i = 1; i <= 21; ++i) tooMany.append({i, i * 1000, cross(1, 0), {}, {}, {}});
        QCOMPARE(failure([&] { c.upload(tooMany); }), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(send(port_, "GET", base + "/events?after=-1").code(), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(send(port_, "GET", base + "/events?waitMs=25001").code(), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(send(port_, "GET", base + "/snapshot?waitMs=abc").code(), QStringLiteral("INVALID_REQUEST"));

        // 重复和更旧的点被忽略
        Driver truth({cross(1, 0), cross(1, 20)});
        for (int i = 0; i < 6; ++i) c.feed(truth.next());
        QCOMPARE(c.state.position->sequence, 6);
        QVERIFY(c.state.simulated && std::abs(c.state.position->at.y() - cross(1, 0).y()) < 1e-5);
        const auto left = *c.state.remainingDistanceMeters;
        QCOMPARE(c.upload({{3, c.time - 3000, cross(1, 1), 5., 10., {}}, {6, c.time, cross(5, 5), 5., 10., {}}}).acceptedSequence, 6);
        QCOMPARE(c.upload({{7, c.time - 1, cross(5, 5), 5., 10., {}}}).acceptedSequence, 6);  // 时间倒退
        QTest::qWait(100);
        QCOMPARE(*c.snapshot().remainingDistanceMeters, left);

        // 暂停：不处理定位；重复暂停不报错也不产生事件；同一 clientActionId 只执行一次。
        c.poll();
        QVERIFY(c.act("pause", {}, "action-0001").paused);
        QVERIFY(c.act("pause").paused);
        c.upload({{++c.sequence, c.time += 1000, cross(1, 3), 5., 10., {}}});
        QTest::qWait(100);
        QVERIFY(c.snapshot().paused && *c.state.remainingDistanceMeters == left);
        QVERIFY(!c.act("resume").paused);
        QVERIFY(c.act("pause", {}, "action-0001").paused);  // 重放旧响应，不会再次暂停
        QVERIFY(!c.snapshot().paused);
        const int before = c.events.size();
        c.poll();
        QStringList added;
        for (int i = before; i < c.events.size(); ++i) added += c.events[i].type;
        QCOMPARE(added, (QStringList{"paused", "resumed"}));
        QCOMPARE(failure([&] { c.act("jump"); }), QStringLiteral("INVALID_REQUEST"));
        QCOMPARE(failure([&] { c.act("stop", cross(1, 1)); }), QStringLiteral("INVALID_REQUEST"));
        for (int i = 0; i < 4; ++i) c.feed(truth.next());
        QCOMPARE(c.state.position->sequence, c.sequence);

        // 停止：正在等待的一方立即收到 stopped；此后没有任何事件，定位被拒绝。
        c.poll();
        QString waited;
        qint64 waitedMs = 0;
        std::thread waiting([&] {
            Client other(address()); other.id = c.id; other.after = c.after;
            QElapsedTimer t; t.start();
            const auto n = other.poll(20000);
            waitedMs = t.elapsed();
            waited = n.events.isEmpty() ? QString() : n.events.last().type + ":" + n.events.last().reason;
        });
        QTest::qWait(200);
        c.upload({{++c.sequence, c.time += 1000, truth.next(), 5., 10., {}}});  // 停止时还有匹配在进行
        const auto stopped = c.act("stop");
        waiting.join();
        QCOMPARE(waited, QStringLiteral("stopped:client"));
        QVERIFY(waitedMs < 3000);
        QCOMPARE(stopped.status, QStringLiteral("stopped"));
        QCOMPARE(c.act("stop").status, QStringLiteral("stopped"));  // 重复停止不报错
        QTest::qWait(300);
        c.poll();
        QCOMPARE(c.events.last().type, QStringLiteral("stopped"));
        QCOMPARE(c.after, stopped.lastEventSequence);
        QCOMPARE(failure([&] { c.poll(500); }), QStringLiteral("SESSION_ENDED"));
        QCOMPARE(failure([&] { c.snapshot(); }), QStringLiteral("SESSION_ENDED"));
        QCOMPARE(failure([&] { c.upload({{100, c.time + 5000, cross(1, 1), {}, {}, {}}}); }), QStringLiteral("SESSION_ENDED"));
        QCOMPARE(failure([&] { c.act("resume"); }), QStringLiteral("SESSION_ENDED"));
        QTRY_COMPARE(activeSessions(), 1);

        // 日志里没有会话编号、坐标和播报内容。
        const auto log = logText();
        QVERIFY(log.contains("/navigation/sessions/{id}/locations") && !log.contains(c.id.toUtf8()) && !log.contains("30.59") && !log.contains("东西"));
    }

    // 主动重算：换目的地成功；失败时继续使用原路线。
    void rerouteOnRequest() {
        QVERIFY(startCity());
        Client c(address());
        c.create(from(cross(1, 0), cross(1, 20)));
        Driver truth({cross(1, 0), cross(1, 20)});
        for (int i = 0; i < 15; ++i) c.feed(truth.next());
        c.poll();
        const auto finished = [&] {
            for (int i = 0; i < 500; ++i) { if (!c.snapshot().rerouting) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
            return false;
        };
        c.act("reroute", QPointF(114.9, 30.9));
        QVERIFY(finished());
        QCOMPARE(c.state.routeRevision, 1);
        c.poll();
        QCOMPARE(c.events.last().type, QStringLiteral("rerouteFailed"));
        QVERIFY(c.events.last().message.contains(QStringLiteral("道路")));

        c.act("reroute", cross(12, 10));
        QVERIFY(finished());
        const auto route = c.snapshot(0, 0, 1).route;
        QVERIFY(route && c.state.routeRevision == 2);
        QVERIFY(metres(route->polyline.first(), truth.position()) < 60 && metres(route->polyline.last(), cross(12, 10)) < 5);
        c.poll();
        QVERIFY(c.spoken().last().startsWith(QStringLiteral("已为您重新规划路线")));
        truth.follow(route->polyline);
        for (int i = 0; i < 400 && c.state.status != "arrived"; ++i) c.feed(truth.next());
        QCOMPARE(c.state.status, QStringLiteral("arrived"));
        QVERIFY(metres(c.state.position->at, cross(12, 10)) < 40);
        QCOMPARE(failure([&] { c.act("reroute"); }), QStringLiteral("ACTION_NOT_ALLOWED"));
        QCOMPARE(c.act("stop").status, QStringLiteral("stopped"));
    }

    // 多个会话同时进行，互不影响；人数已满时拒绝；停掉一半，其余继续。
    void sessionsAreIsolated() {
        QVERIFY(startCity());
        constexpr int n = 8;
        std::vector<std::unique_ptr<Client>> clients;
        QVector<double> matchMs[n];
        for (int i = 0; i < n; ++i) clients.push_back(std::make_unique<Client>(address()));
        const auto row = [](int i) { return std::array{0, 1, 2, 5, 6, 7, 8, 11}[i]; };  // 都是可以行车的双向道路
        QStringList problems[n];
        const auto parallel = [&](const std::function<void(int, Client&)>& f) {
            std::vector<std::thread> threads;
            for (int i = 0; i < n; ++i) threads.emplace_back([&, i] { if (const auto e = failure([&] { f(i, *clients[i]); }); !e.isEmpty()) problems[i] += e; });
            for (auto& t : threads) t.join();
        };
        const auto allGood = [&] { for (int i = 0; i < n; ++i) if (!problems[i].isEmpty()) { qWarning() << i << problems[i]; return false; } return true; };
        parallel([&](int i, Client& c) { c.create(from(cross(row(i), 0), cross(row(i), 12 + i))); });
        QVERIFY(allGood());
        QCOMPARE(activeSessions(), n);
        QCOMPARE(failure([&] { Client extra(address()); extra.create(from(cross(1, 0), cross(1, 5))); }), QStringLiteral("SESSION_LIMIT"));

        std::vector<Driver> drivers;
        for (int i = 0; i < n; ++i) drivers.emplace_back(QVector<QPointF>{cross(row(i), 0), cross(row(i), 12 + i)});
        parallel([&](int i, Client& c) { c.feed(drivers[i].next()); });  // 第一个点还不能匹配
        const auto drive = [&](int steps) {
            parallel([&](int i, Client& c) {
                if (c.state.status == "stopped") return;
                for (int k = 0; k < steps; ++k) {
                    QElapsedTimer t; t.start();
                    c.feed(drivers[i].next());
                    matchMs[i].append(t.nsecsElapsed() / 1e6);
                    if (!c.state.position || std::abs(c.state.position->at.y() - cross(row(i), 0).y()) > 2e-5 || c.state.routeRevision != 1) throw std::runtime_error("串到了别的会话");
                }
                c.poll();
            });
        };
        drive(40);
        QVERIFY(allGood());
        for (int i = 0; i < n; ++i) for (const auto& text : clients[i]->spoken())
            QVERIFY2(!text.contains("东西") || text.contains(QStringLiteral("东西%1路").arg(row(i))), qPrintable(text));
        // 停掉一半
        for (int i = 0; i < n; i += 2) { clients[i]->act("stop"); clients[i]->state.status = "stopped"; }
        QTRY_COMPARE(activeSessions(), n / 2);
        drive(30);
        QVERIFY(allGood());
        for (int i = 0; i < n; ++i) {
            auto& c = *clients[i];
            if (i % 2 == 0) { c.poll(); QCOMPARE(c.events.last().type, QStringLiteral("stopped")); QCOMPARE(failure([&] { c.poll(); }), QStringLiteral("SESSION_ENDED")); }
            else QCOMPARE(c.sequence, 71);
            for (int k = 0; k < c.events.size(); ++k) QCOMPARE(c.events[k].sequence, qint64(k + 1));
        }
        Client again(address());
        again.create(from(cross(1, 0), cross(1, 5)));  // 名额已归还
        QVector<double> all;
        for (const auto& m : matchMs) all += m;
        std::sort(all.begin(), all.end());
        qInfo() << "8 个会话并发，上传到取得匹配结果：中位" << all[all.size() / 2] << "P95" << all[int(all.size() * .95)] << "ms，样本" << all.size();
    }

    // 用同一个 routeId 开始的几个会话共用一份路网，同时偏航重算，结果相同。
    void sessionsShareRoads() {
        QVERIFY(startCity());
        const auto body = send(port_, "POST", "/routes", protocol::routeQueryBody({"city", cross(1, 0), cross(1, 20), "driving"})).body;
        const QString routeId = QJsonDocument::fromJson(body).object()["routeId"].toString();
        constexpr int n = 6;
        QStringList problems[n], spoken[n];
        QVector<QPointF> routes[n];
        std::vector<std::thread> threads;
        for (int i = 0; i < n; ++i) threads.emplace_back([&, i] {
            problems[i] += failure([&] {
                Client c(address());
                c.create({{}, routeId, {}});
                Driver truth({cross(1, 0), cross(1, 7), cross(9, 7)});
                for (int k = 0; k < 150 && c.state.routeRevision == 1; ++k) c.feed(truth.next());
                const auto route = c.snapshot(0, 0, 1).route;
                if (!route) throw std::runtime_error("没有重算");
                routes[i] = route->polyline;
                c.poll();
                spoken[i] = c.spoken();
                c.act("stop");
            });
        });
        for (auto& t : threads) t.join();
        for (int i = 0; i < n; ++i) {
            QCOMPARE(problems[i], QStringList{QString()});
            QCOMPARE(routes[i], routes[0]);
            QCOMPARE(spoken[i], spoken[0]);
        }
    }

    // 闲置、暂停中闲置、到达后保留、服务停止。
    void sessionsAreCleanedUp() {
        server::SessionLimits limits;
        limits.idleMs = 700; limits.pausedIdleMs = 1800; limits.arrivedMs = 400;
        QVERIFY(startCity(limits));
        Client idle(address()), paused(address()), polling(address()), arrived(address());
        idle.create(from(cross(1, 0), cross(1, 20)));
        paused.create(from(cross(2, 0), cross(2, 20)));
        polling.create(from(cross(5, 0), cross(5, 20)));
        arrived.create(from(cross(6, 0), cross(6, 4)));
        paused.act("pause");
        Driver truth({cross(6, 0), cross(6, 4)});
        QElapsedTimer t; t.start();
        std::thread waiting([&] { while (t.elapsed() < 1500) polling.poll(300); });  // 一直有人在等事件，不算闲置
        for (int i = 0; i < 60 && arrived.state.status != "arrived"; ++i) arrived.feed(truth.next());
        waiting.join();
        QCOMPARE(activeSessions(), 2);
        idle.poll(); arrived.poll();
        QCOMPARE(idle.events.last().type + idle.events.last().reason, QStringLiteral("stoppedidle"));
        QCOMPARE(arrived.events.last().type + arrived.events.last().reason, QStringLiteral("stoppedarrived"));
        QVERIFY(arrived.types().contains("arrived"));
        QCOMPARE(failure([&] { arrived.snapshot(); }), QStringLiteral("SESSION_ENDED"));
        QTRY_COMPARE_WITH_TIMEOUT(activeSessions(), 0, 5000);
        paused.poll();
        QCOMPARE(paused.events.last().reason, QStringLiteral("idle"));
        // 服务停止时不等待正在进行的长轮询和会话。
        Client last(address());
        last.create(from(cross(1, 0), cross(1, 20)));
        QString ended;
        std::thread poller([&] { ended = failure([&] { last.poll(); last.poll(20000); }); });
        QTest::qWait(100);
        t.restart();
        server_->stop();
        QVERIFY2(t.elapsed() < 2000, qPrintable(QString::number(t.elapsed())));
        poller.join();
        QVERIFY(!ended.isEmpty());
    }

    // 客户端断网：保留画面、说明原因，恢复后接着导航；播报不重复；暂停状态补送。
    void reconnects() {
        QVERIFY(startCity());
        Relay relay(port_);
        const quint16 direct = port_;
        port_ = relay.serverPort();
        const auto map = openRemote();
        QVERIFY(map);
        app::NavigationWorkflow flow;
        flow.openMap(map);
        flow.setRouteMode(app::RouteMode::Driving);
        flow.plan(cross(1, 0), cross(12, 16));
        QTRY_VERIFY_WITH_TIMEOUT(!flow.busy(), 10000);
        QVERIFY2(flow.lastResult().ok && !flow.state().routeHandle.isEmpty(), qPrintable(flow.status()));
        Feed feed;
        feed.type = contracts::SourceKind::Real;  // 与模拟定位走同一流程，但必须如实标注
        feed.start();
        const auto run = map->createNavigation(&flow);
        QStringList spoken, reasons;
        connect(run.get(), &app::NavigationRun::announcement, this, [&](const QString& t) { spoken += t; });
        connect(run.get(), &app::NavigationRun::interrupted, this, [&](const QString& r) { reasons += r; });
        connect(run.get(), &app::NavigationRun::failed, this, [&](const QString& r) { reasons += r; });
        QVERIFY(run->start(&feed));
        Driver truth(flow.state().route);
        QVector<double> delays;  // 定位产生 → 界面拿到匹配位置
        const auto step = [&](int waitMs = 2000) {
            QElapsedTimer t; t.start();
            feed.publish(truth.next());
            const bool ok = settle([&] { return run->arrived() || run->matchedSeq() >= feed.seq; }, waitMs);
            delays += t.nsecsElapsed() / 1e6;
            return ok;
        };
        for (int i = 0; i < 50 && !run->matched(); ++i) { feed.publish(truth.next()); QTest::qWait(100); }  // 开始时要先准备路网
        for (int i = 0; i < 20; ++i) QVERIFY2(step(5000), qPrintable(run->activity().matchProblem));
        port_ = direct;
        QCOMPARE(activeSessions(), 1);
        QCOMPARE(run->snapshot()->source, contracts::SourceKind::Real);

        relay.cut();
        const auto shown = *run->matched();
        QTRY_VERIFY_WITH_TIMEOUT(run->activity().linkProblem.contains(QStringLiteral("正在重连")), 3000);
        for (int i = 0; i < 12; ++i) step(150);
        QCOMPARE(*run->matched(), shown);  // 停在最后的位置
        run->setPaused(true);
        QTest::qWait(300);
        relay.restore();
        QTRY_VERIFY_WITH_TIMEOUT(run->activity().linkProblem.isEmpty(), 8000);
        Client peek(address());
        QTRY_VERIFY_WITH_TIMEOUT(run->snapshot() && run->snapshot()->paused, 3000);
        run->setPaused(false);
        QTest::qWait(300);
        feed.publish(truth.next());  // 继续后重新积累定位点
        QVERIFY(step(6000));
        QVERIFY(run->matched() != shown);
        QCOMPARE(activeSessions(), 1);  // 还是原来的会话

        relay.cutAfter = "\"type\":\"arrived\"";  // 刚收到“到达”就断网：恢复后仍要播报并结束
        for (int i = 0; i < 400 && !run->arrived() && !relay.isCut(); ++i) {
            if (i == 40 || i == 60) { relay.cut(); QTest::qWait(50); relay.restore(); }  // 短暂抖动
            step();
        }
        QVERIFY(relay.isCut() && !run->arrived());
        QTest::qWait(300);
        relay.restore();
        QTRY_VERIFY_WITH_TIMEOUT(run->arrived(), 8000);
        QVERIFY2(reasons.isEmpty(), qPrintable(reasons.join(";")));
        QCOMPARE(QSet<QString>(spoken.begin(), spoken.end()).size(), spoken.size());  // 没有重复播报
        QCOMPARE(spoken.last(), QStringLiteral("您已到达目的地，本次导航结束"));
        QCOMPARE(run->snapshot()->remainingDistanceM.value_or(-1), 0.0);
        std::sort(delays.begin(), delays.end());
        qInfo() << "定位到显示的延迟：中位" << delays[delays.size() / 2] << "P95" << delays[int(delays.size() * .95)] << "ms，样本" << delays.size();
        QVERIFY(!flow.liveNavigation().active);
        QTRY_COMPARE_WITH_TIMEOUT(activeSessions(), 0, 5000);  // 到达后通知服务端释放
    }

    // 网络“假死”（连接没有断开，但收不到数据）：几秒内接着导航，播报也一起恢复，不等长轮询超时。
    void recoversFromStalledNetwork() {
        QVERIFY(startCity());
        Relay relay(port_);
        port_ = relay.serverPort();
        const auto map = openRemote();
        QVERIFY(map);
        app::NavigationWorkflow flow;
        flow.openMap(map);
        flow.setRouteMode(app::RouteMode::Driving);
        flow.plan(cross(1, 0), cross(12, 16));
        QTRY_VERIFY_WITH_TIMEOUT(!flow.busy() && flow.lastResult().ok, 10000);
        Feed feed;
        feed.start();
        const auto run = map->createNavigation(&flow);
        int spoken = 0;
        connect(run.get(), &app::NavigationRun::announcement, this, [&] { ++spoken; });
        QVERIFY(run->start(&feed));
        Driver truth(flow.state().route);
        for (int i = 0; i < 50 && !run->matched(); ++i) { feed.publish(truth.next()); QTest::qWait(100); }
        QVERIFY(run->matched());
        QTest::qWait(300);  // 事件的长轮询已经在等
        relay.stall();
        spoken = 0;
        QElapsedTimer t;
        t.start();
        const auto before = run->matchedSeq();
        double positionS = -1, speechS = -1;
        while (t.elapsed() < 25000 && (positionS < 0 || speechS < 0)) {
            feed.publish(truth.next());
            QTest::qWait(200);
            if (positionS < 0 && run->matchedSeq() > before + 1 && run->activity().linkProblem.isEmpty()) positionS = t.elapsed() / 1000.;
            if (speechS < 0 && spoken > 0) speechS = t.elapsed() / 1000.;
        }
        qInfo() << "网络假死后恢复：位置" << positionS << "秒，播报" << speechS << "秒";
        QVERIFY(positionS > 0 && positionS < 14 && speechS > 0 && speechS < 16);
    }

    // 开始和进行中的各种失败：说明原因，不留下半截状态。
    void failuresAreExplained() {
        server::SessionLimits limits;
        limits.maxSessions = 1;
        QVERIFY(startCity(limits));
        const auto map = openRemote();
        QVERIFY(map);
        app::NavigationWorkflow flow;
        flow.openMap(map);
        flow.plan(cross(1, 0), cross(1, 20));
        QTRY_VERIFY_WITH_TIMEOUT(!flow.busy() && flow.lastResult().ok, 10000);
        Feed feed;
        feed.start();
        QString reason;
        auto run = map->createNavigation(&flow);
        bool byUser = false;
        const auto watch = [&] {
            reason.clear();
            connect(run.get(), &app::NavigationRun::failed, this, [&](const QString& r) { reason = r; byUser = false; });
            connect(run.get(), &app::NavigationRun::interrupted, this, [&](const QString& r) { reason = r; byUser = true; });
        };
        // 与真实使用一样持续上传，直到有匹配位置。
        const auto matched = [&] {
            for (int i = 0; i < 80 && !run->matched() && reason.isEmpty(); ++i) { feed.publish(cross(1, 0.1 * i)); QTest::qWait(100); }
            return run->matched().has_value();
        };
        watch();
        // 人数已满
        Client other(address());
        other.create(from(cross(2, 0), cross(2, 20)));
        QVERIFY(run->start(&feed));
        QVERIFY(flow.liveNavigation().active);
        QTRY_VERIFY_WITH_TIMEOUT(reason.contains(QStringLiteral("人数已满")), 5000);
        QVERIFY(!flow.liveNavigation().active && flow.state().route.size() > 1);
        other.act("stop");
        // 改了目的地：与本机导航一样停止，并释放服务端会话
        run = map->createNavigation(&flow);
        watch();
        QVERIFY(run->start(&feed));
        QVERIFY2(matched(), qPrintable(reason));
        QCOMPARE(activeSessions(), 1);
        flow.setEndpoint(false, cross(5, 5));
        QVERIFY(!reason.isEmpty() && byUser && !run->matched());
        QTRY_COMPARE_WITH_TIMEOUT(activeSessions(), 0, 5000);
        // 服务端重启：会话已丢失，提示重新开始
        flow.plan(cross(1, 0), cross(1, 20));
        QTRY_VERIFY_WITH_TIMEOUT(!flow.busy() && flow.lastResult().ok, 10000);
        run = map->createNavigation(&flow);
        watch();
        QVERIFY(run->start(&feed));
        QVERIFY2(matched(), qPrintable(reason));
        server_.reset();
        QTRY_VERIFY_WITH_TIMEOUT(run->activity().linkProblem.contains(QStringLiteral("正在重连")), 8000);
        QVERIFY(start());
        QTRY_VERIFY_WITH_TIMEOUT(reason.contains(QStringLiteral("请重新开始")), 12000);
        QVERIFY(!byUser);
        // 路线编号随服务端重启失效：用同样的起终点重新计算，仍能开始
        run = map->createNavigation(&flow);
        watch();
        QVERIFY(run->start(&feed));
        QVERIFY2(matched(), qPrintable(reason));
        run.reset();
        QTRY_COMPARE_WITH_TIMEOUT(activeSessions(), 0, 5000);
        // 服务器不可用时开始：重试几次后说明原因
        server_.reset();
        run = map->createNavigation(&flow);
        watch();
        QVERIFY(run->start(&feed));
        QTRY_VERIFY_WITH_TIMEOUT(reason.contains(QStringLiteral("服务器没有运行")), 15000);
        QElapsedTimer t; t.start();
        QVERIFY(run->start(&feed));
        run.reset();  // 立即放弃，不等待网络
        QVERIFY(t.elapsed() < 1000);
    }

private:
    // 在“在线地图”页连接服务器，打开第 row 个地图。
    void openInWindow(app::MainWindow& window, int row) {
        window.resize(1280, 800);
        window.show();
        window.setCurrentPage("online");
        auto* page = window.findChild<app::OnlinePage*>("onlinePage");
        page->findChild<QLineEdit*>("onlineServer")->setText(address());
        page->findChild<QLineEdit*>("onlineToken")->setText(QLatin1String(kToken));
        page->findChild<QPushButton*>("onlineConnect")->click();
        QTRY_VERIFY_WITH_TIMEOUT(!page->busy(), 10000);
        page->findChild<QListWidget*>("onlineMapList")->setCurrentRow(row);
        page->findChild<QPushButton*>("onlineOpen")->click();
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool() && canvas->property("realDataset").toBool(), 60000);
    }

private slots:
    // 桌面程序，本机没有地图数据：规划 → 模拟行驶 → 拖离路线 → 重算 → 到达。
    void drivesInTheWindow() {
        QVERIFY(publish(importCity(cityOsm(40))));
        QVERIFY(startProcess(data()));
        ui::Theme theme;
        theme.apply(*qApp);
        app::MainWindow window(theme, nullptr, dir_->filePath("empty-imports"));
        openInWindow(window, 0);
        if (QTest::currentTestFailed()) return;
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        auto* flow = window.workflow();
        flow->setRouteMode(app::RouteMode::Driving);
        flow->setEndpoint(true, cross(1, 1));
        flow->setEndpoint(false, cross(1, 21));
        auto* drive = window.findChild<ui::SimulatedDrive*>("simulatedDrive");
        drive->setAutoTick(false);
        window.findChild<QPushButton*>("calculateRoute")->click();
        QTRY_VERIFY2_WITH_TIMEOUT(window.findChild<QPushButton*>("navigationStart")->isVisible(), qPrintable(flow->status()), 20000);
        window.findChild<QPushButton*>("navigationStart")->click();
        QTRY_VERIFY2_WITH_TIMEOUT(drive->active(), qPrintable(flow->status()), 20000);
        QVERIFY(!drive->real() && canvas->property("navigationActive").toBool());
        const auto second = [&] {
            drive->tick(int(1000 / drive->speedMultiplier()));
            (void)QTest::qWaitFor([&] { return drive->arrived() || (drive->snapshot() && drive->snapshot()->currentPosition->seq >= drive->fixCount()); }, 1500);
        };
        for (int i = 0; i < 12; ++i) second();
        QVERIFY2(drive->matchedPosition(), qPrintable(drive->phase()));
        QVERIFY(std::abs(drive->matchedPosition()->y() - cross(1, 0).y()) < 2e-5);
        QVERIFY(drive->phase().startsWith(QStringLiteral("导航中")));
        QVERIFY(drive->snapshot()->guidance && !drive->snapshot()->guidance->text.isEmpty());
        QTRY_VERIFY(drive->spokenLog().first().startsWith(QStringLiteral("开始导航")));
        const auto save = [&](const char* name) { if (const QString d = qEnvironmentVariable("P1_CAPTURE_DIR"); !d.isEmpty()) { QTest::qWait(400); window.grab().save(d + "/" + name); } };
        QVERIFY(window.findChild<QWidget*>("roadChip")->isVisible());  // 当前道路名
        save("online-navigation-test.png");
        // 暂停和继续
        auto* pause = window.findChild<QPushButton*>("navigationPause");
        QVERIFY(pause && pause->isVisible() && pause->isEnabled());
        pause->click();
        QVERIFY(drive->paused());
        QTest::qWait(300);
        pause->click();
        // 拖到两条街以外，直到服务端换了路线
        const auto old = flow->state().route;
        drive->beginDrag();
        drive->dragTo(cross(6, 8));
        for (int i = 0; i < 40 && drive->rerouteCount() == 0; ++i) second();
        QVERIFY2(drive->rerouteCount() >= 1, qPrintable(drive->phase()));
        QVERIFY(flow->state().route != old && drive->spokenLog().contains(QStringLiteral("您已偏离路线，正在重新规划")));
        drive->endDrag();
        QVERIFY(drive->onRoute());
        drive->setSpeedMultiplier(4);
        for (int i = 0; i < 600 && !drive->arrived(); ++i) second();
        QVERIFY2(drive->arrived(), qPrintable(drive->phase()));
        QCOMPARE(drive->spokenLog().last(), QStringLiteral("您已到达目的地，本次导航结束"));
        QVERIFY(canvas->property("navigationArrived").toBool());
        QTest::qWait(300);
        QVERIFY(drive->arrived());
        window.findChild<QPushButton*>("navigationStop")->click();
        QVERIFY(!drive->active() && flow->state().route.size() > 1);
        // 服务端重启后会话丢失：停止导航，在地图上说明原因，路线保留。
        window.findChild<QPushButton*>("navigationStart")->click();
        QVERIFY(drive->active());
        for (int i = 0; i < 5; ++i) second();
        stopProcess();
        QVERIFY(startProcess(data()));
        QTRY_VERIFY_WITH_TIMEOUT(!drive->active(), 15000);
        QVERIFY2(canvas->property("mapNotice").toString().contains(QStringLiteral("请重新开始")), qPrintable(canvas->property("mapNotice").toString()));
        QVERIFY(flow->state().route.size() > 1);
        // 再开始一次就直接关窗口：不会卡住。
        window.findChild<QPushButton*>("navigationStart")->click();
        QVERIFY(drive->active());
        QTest::qWait(200);
    }

    // 真实数据、真实时间（默认跳过）：在线打开湖北，模拟车辆行驶 20 秒；记录内存并截图。
    void realWindow() {
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        QVERIFY(startProcess(published, {"--quiet"}));
        ui::Theme theme;
        theme.apply(*qApp);
        app::MainWindow window(theme, nullptr, dir_->filePath("empty-imports"));
        openInWindow(window, 0);
        if (QTest::currentTestFailed()) return;
        auto* flow = window.workflow();
        auto* drive = window.findChild<ui::SimulatedDrive*>("simulatedDrive");
        flow->setRouteMode(app::RouteMode::Driving);
        flow->setEndpoint(true, {114.3050, 30.5930});
        flow->setEndpoint(false, {114.3600, 30.5500});
        window.findChild<QPushButton*>("calculateRoute")->click();
        QTRY_VERIFY2_WITH_TIMEOUT(window.findChild<QPushButton*>("navigationStart")->isVisible(), qPrintable(flow->status()), 20000);
        window.findChild<QPushButton*>("navigationStart")->click();
        QElapsedTimer t; t.start();
        QTRY_VERIFY2_WITH_TIMEOUT(drive->matchedPosition().has_value(), qPrintable(flow->status()), 20000);
        const double shown = t.elapsed() / 1000.;
        QTest::qWait(20000);
        QVERIFY2(drive->active() && drive->phase().startsWith(QStringLiteral("导航中")), qPrintable(drive->phase()));
        const auto truth = *drive->truePosition(), at = *drive->matchedPosition();
        QVERIFY2(metres(truth, at) < 60, qPrintable(QString::number(metres(truth, at))));
        const auto rss = [](const QString& process) {
            QFile f("/proc/" + process + "/status");
            if (f.open(QIODevice::ReadOnly)) for (const auto& line : f.readAll().split('\n')) if (line.startsWith("VmHWM:")) return line.simplified().split(' ').value(1).toInt() / 1024;
            return 0;
        };
        qInfo() << "点“导航”到出现匹配位置" << shown << "秒；路线" << flow->state().distanceM << "米；内存峰值：客户端" << rss("self") << "MB，服务端" << rss(QString::number(process_->processId())) << "MB";
        qInfo() << drive->spokenLog();
        if (const QString d = qEnvironmentVariable("P1_CAPTURE_DIR"); !d.isEmpty()) {
            window.grab().save(d + "/online-navigation-hubei.png");
            process_->kill(); process_->waitForFinished();
            QTRY_VERIFY_WITH_TIMEOUT(drive->phase().contains(QStringLiteral("正在重连")), 8000);
            QTest::qWait(300);
            window.grab().save(d + "/online-navigation-reconnecting.png");
        }
        window.findChild<QPushButton*>("navigationStop")->click();
        QVERIFY(!drive->active());
    }

    // 真实数据的在线 3D（默认跳过）：3D 城市图层与 3D 导航。需要有 OpenGL 的显示器；没有显卡时设 P1_MAP_GPU=software。
    // 设置 P1_CAPTURE_DIR 时截图。
    void realWindow3d_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QPointF>("from");
        QTest::addColumn<QPointF>("to");
        QTest::newRow("hubei") << "湖北" << QPointF(114.3160, 30.5290) << QPointF(114.3560, 30.5370);
        QTest::newRow("singapore") << "新加坡" << QPointF(103.8500, 1.2900) << QPointF(103.8650, 1.3100);
    }
    void realWindow3d() {
        QFETCH(QString, name);
        QFETCH(QPointF, from);
        QFETCH(QPointF, to);
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        ui::Theme theme;
        theme.apply(*qApp);
        app::MainWindow window(theme, nullptr, dir_->filePath("empty-imports"));
        window.resize(1280, 800);
        window.show();
        window.setCurrentPage("map");
        auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
        if (!canvas->property("openGlAvailable").toBool()) QSKIP("没有可用的 OpenGL");
        const bool gpu = canvas->property("gpuAvailable").toBool();
        QVERIFY(startProcess(published, {"--quiet"}));
        openInWindow(window, QTest::currentDataTag() == QLatin1String("hubei") ? 0 : 1);
        if (QTest::currentTestFailed()) return;
        const QString tag = QString::fromLatin1(QTest::currentDataTag());
        const auto save = [&](const char* what) {
            const QString d = qEnvironmentVariable("P1_CAPTURE_DIR");
            if (d.isEmpty()) return;
            // 地图上的文字由 QPainter 画在 OpenGL 层里，只有该层自己的帧缓冲里有；再把浮层画上去。
            auto* layer = window.findChild<QOpenGLWidget*>("mapGlLayer");
            QImage image = window.grab().toImage().convertToFormat(QImage::Format_ARGB32_Premultiplied);
            if (!layer) { image.save(d + "/online-3d-" + tag + "-" + what + ".png"); return; }  // 没有 GPU：画面就在窗口里
            QPainter p(&image);
            p.drawImage(QRect(layer->mapTo(&window, QPoint()), layer->size()), layer->grabFramebuffer());
            for (auto* panel : canvas->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
                if (panel != layer && panel->isVisible()) panel->render(&p, panel->mapTo(&window, QPoint()), {}, QWidget::DrawChildren);
            image.save(d + "/online-3d-" + tag + "-" + what + ".png");
        };
        auto* flow = window.workflow();
        auto* page = window.findChild<QWidget*>("mapPage");
        auto* drive = window.findChild<ui::SimulatedDrive*>("simulatedDrive");
        auto* city = window.findChild<QAction*>("map3dLayer");
        QVERIFY(city->isEnabled());
        flow->setRouteMode(app::RouteMode::Driving);
        flow->setEndpoint(true, from);
        flow->setEndpoint(false, to);
        window.findChild<QPushButton*>("calculateRoute")->click();
        QTRY_VERIFY2_WITH_TIMEOUT(window.findChild<QPushButton*>("navigationStart")->isVisible(), qPrintable(flow->status()), 20000);
        // 3D 城市图层：放大到看得到建筑。
        QTest::qWait(500);
        city->trigger();
        for (int i = 0; i < 12 && canvas->property("mapPitch").toDouble() < 1; ++i) {
            QMetaObject::invokeMethod(page, "zoomIn");
            QTest::qWait(400);
        }
        QElapsedTimer t;
        t.start();
        const auto complete = [&] { return canvas->property("buildingCount").toInt() > 0 && canvas->property("buildingsComplete").toBool() && canvas->property("tilesComplete").toBool(); };
        QTRY_VERIFY2_WITH_TIMEOUT(complete(), qPrintable(canvas->property("mapNotice").toString()), 20000);
        const double cityMs = t.elapsed();
        const int buildings = canvas->property("buildingCount").toInt();
        QTest::qWait(1000);
        save("city");
        // 3D 导航：有 GPU 时自动进入，没有时先选 3D 城市；车辆在镜头固定的位置，显示当前道路和车道。
        city->setChecked(false);
        window.findChild<QAction*>("mapFlatLayer")->trigger();
        if (!gpu) city->trigger();
        window.findChild<QPushButton*>("navigationStart")->click();
        QVERIFY(drive->active() && city->isChecked());
        QTRY_VERIFY2_WITH_TIMEOUT(drive->matchedPosition().has_value(), qPrintable(drive->phase()), 20000);
        const auto frames = canvas->property("gpuFrames").toULongLong();
        t.start();
        bool road = false, lanes = false;
        QVector<double> ground, scene;  // 每帧画地面和画其余内容的毫秒数，每 250 毫秒取一次
        const int limitMs = qEnvironmentVariableIsSet("P1_DRIVE_MS") ? qEnvironmentVariableIntValue("P1_DRIVE_MS") : 45000;
        while (t.elapsed() < limitMs && drive->active() && !drive->arrived() && !(lanes && t.elapsed() > 15000)) {
            QTest::qWait(250);
            road |= window.findChild<QWidget*>("roadChip")->isVisible();
            ground.append(canvas->property("groundPaintMs").toDouble());
            scene.append(canvas->property("gpuPaintMs").toDouble());
            if (!lanes && window.findChild<QWidget*>("lanePanel")->isVisible()) {
                lanes = true;
                QTest::qWait(600);
                save("lanes");
            }
        }
        const double fps = double(canvas->property("gpuFrames").toULongLong() - frames) * 1000 / t.elapsed();
        QVERIFY(drive->active() && canvas->property("map3dShown").toBool() && canvas->property("navigationFollowing").toBool());
        QCOMPARE(canvas->property("mapPitch").toDouble(), 54.);
        QVERIFY(road);
        const auto median = [](QVector<double> v) { std::sort(v.begin(), v.end()); return v.isEmpty() ? 0. : v[v.size() / 2]; };
        qInfo().noquote() << "画布" << canvas->size() * canvas->devicePixelRatioF() << "像素；每帧中位：地面" << QString::number(median(ground), 'f', 1) << "毫秒，其余" << QString::number(median(scene), 'f', 1) << "毫秒";
        QVERIFY2(!canvas->property("mapNotice").toString().contains(QStringLiteral("3D 建筑")), qPrintable(canvas->property("mapNotice").toString()));
        save("drive");
        const auto rss = [](const QString& process) {
            QFile f("/proc/" + process + "/status");
            if (f.open(QIODevice::ReadOnly)) for (const auto& line : f.readAll().split('\n')) if (line.startsWith("VmHWM:")) return line.simplified().split(' ').value(1).toInt() / 1024;
            return 0;
        };
        qInfo().noquote() << name << "：3D 建筑" << buildings << "栋，倾斜后" << cityMs << "毫秒内载入完；导航" << t.elapsed() / 1000 << "秒，平均每秒" << QString::number(fps, 'f', 1) << "帧；车道面板"
                          << (lanes ? "出现过" : "没有出现（这一段没有标注）") << "；内存峰值：客户端" << rss("self") << "MB，服务端" << rss(QString::number(process_->processId())) << "MB";
        window.findChild<QPushButton*>("navigationStop")->click();
        QVERIFY(!drive->active());
    }

    // 没有令牌不能使用任何导航接口。
    void needsToken() {
        QVERIFY(publish(importCity(cityOsm(12))));
        QVERIFY(start([](server::MapServerOptions& o) { o.token = kToken; }));
        const auto health = QJsonDocument::fromJson(send(port_, "GET", "/health").body).object();
        QVERIFY(health["status"] == "ok" && !health.contains("sessions"));  // 不带令牌时不透露会话数
        QCOMPARE(send(port_, "POST", "/navigation/sessions", protocol::navigationStartBody(from(cross(1, 0), cross(1, 8)))).code(), QStringLiteral("UNAUTHORIZED"));
        Client c(address(), kToken);
        c.create(from(cross(1, 0), cross(1, 8)));
        const QByteArray base = "/navigation/sessions/" + c.id.toUtf8();
        for (const char* path : {"/snapshot", "/events"}) QCOMPARE(send(port_, "GET", base + path).status, 401);
        for (const char* path : {"/locations", "/actions"}) QCOMPARE(send(port_, "POST", base + path, "{}").status, 401);
        QCOMPARE(send(port_, "POST", base + "/actions", "action=stop", "application/x-www-form-urlencoded").status, 401);
        QCOMPARE(c.snapshot().status, QStringLiteral("navigating"));
    }

    // 真实数据（默认跳过）：在线与离线的道路名、车道、限速和转弯逐项比较。
    void realRoadsAndLanes_data() { realRoads_data(); }
    void realRoadsAndLanes() {
        QFETCH(QString, id);
        QFETCH(QPointF, centre);
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        const auto offer = server::DatasetCatalog(published).find(id);
        QVERIFY(offer);
        const auto entry = data::ImportedDataset(offer->path).summary();
        QVERIFY(startProcess(published, {"--quiet"}));
        const auto map = openRemote(id, kToken);
        QVERIFY(map);
        QRandomGenerator random(23);
        const auto near = [&] { return centre + QPointF((random.generateDouble() * 2 - 1) * .04, (random.generateDouble() * 2 - 1) * .04); };
        int routes = 0, named = 0, roads = 0, lanes = 0;
        QStringList problems;
        for (int i = 0; i < 60 && routes < 30; ++i) {
            const auto a = near(), b = near();
            const auto mode = std::array{app::RouteMode::Driving, app::RouteMode::Fastest, app::RouteMode::General}[std::size_t(i % 3)];
            app::guidance::RouteGuidance here;
            try {
                const auto r = app::planRoute(entry, nullptr, {a, b, mode, app::RouteAlgorithm::AStar, {}}, noCancel());
                here = app::guidance::buildRouteGuidance(r.network.get(), r.route, mode);
            } catch (const std::exception&) { continue; }  // 附近没有可走的路
            const auto there = offThread([&] { return map->describe(map->planRoute({a, b, mode, {}, {}}, noCancel())); });
            if (mode == app::RouteMode::General) here.speedLimits.clear();  // 接口约定：一般路线不返回限速
            const auto problem = difference(here, there);
            if (!problem.isEmpty()) problems += QStringLiteral("第 %1 对：%2").arg(i).arg(problem);
            ++routes;
            for (const auto& r : here.roads) { ++roads; named += !r.name.isEmpty(); lanes += !r.turnLanes.isEmpty(); }
        }
        qInfo().noquote() << id << "路线" << routes << "条，道路" << roads << "段（有名称" << named << "，有车道方向" << lanes << "），不同" << problems.size();
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
        QVERIFY(routes >= 20 && named > 0);
    }

    // 真实数据（默认跳过）：P1_REAL_DATASET_DIR 为发布目录。启动真正的服务端程序，在真实道路上
    // 与离线导航逐步比较（含开错路和重算），再用同样的轨迹让 8 个会话同时进行。
    void realRoads_data() {
        QTest::addColumn<QString>("id");
        QTest::addColumn<QPointF>("centre");
        QTest::newRow("hubei") << "hubei" << QPointF(114.305, 30.593);
        QTest::newRow("singapore") << "singapore" << QPointF(103.850, 1.300);
    }
    void realRoads() {
        QFETCH(QString, id);
        QFETCH(QPointF, centre);
        const QString published = qEnvironmentVariable("P1_REAL_DATASET_DIR");
        if (published.isEmpty()) QSKIP("未设置 P1_REAL_DATASET_DIR");
        const auto offer = server::DatasetCatalog(published).find(id);
        QVERIFY(offer);
        const auto entry = data::ImportedDataset(offer->path).summary();
        QVERIFY(startProcess(published, {"--requests-per-second", "100000", "--quiet"}));  // 轨迹比实际快很多倍；没有人读取日志，写满管道会卡住
        const auto memory = [&](const char* key) {
            QFile f(QStringLiteral("/proc/%1/status").arg(process_->processId()));
            if (!f.open(QIODevice::ReadOnly)) return 0;
            for (const auto& line : f.readAll().split('\n')) if (line.startsWith(key)) return line.simplified().split(' ').value(1).toInt() / 1024;
            return 0;
        };
        QRandomGenerator random(11);
        const auto plan = [&](QPointF a, QPointF b) { return app::planRoute(entry, nullptr, {a, b, app::RouteMode::Driving, app::RouteAlgorithm::AStar, {}}, noCancel()); };
        const auto near = [&](QPointF p, double d) { return p + QPointF((random.generateDouble() * 2 - 1) * d, (random.generateDouble() * 2 - 1) * d); };
        struct Trip { QPointF a, b; QVector<QPointF> track; QStringList spoken; };
        QVector<Trip> trips;
        QElapsedTimer all; all.start();
        int steps = 0, reroutes = 0, attempts = 0;
        while (trips.size() < 4 && attempts++ < 40) {
            Trip trip{near(centre, 0.03), near(centre, 0.03), {}, {}};
            app::WorkflowResult planned, astray;
            try {
                planned = plan(trip.a, trip.b);
                if (planned.distanceM < 1500 || planned.distanceM > 5000 || planned.tiered) continue;
                astray = plan(planned.route[planned.route.size() / 3], near(centre, 0.03));  // 三分之一处开错路
                if (astray.distanceM < 1500) continue;
            } catch (const std::exception&) { continue; }
            app::NavigationWorkflow flow;
            flow.openRoute(planned);
            Feed feed;
            app::LocalNavigationRun run(&flow);
            connect(&run, &app::NavigationRun::announcement, this, [&](const QString& t) { trip.spoken += t; });
            QVERIFY(run.start(&feed));
            feed.start();
            Client client(address(), kToken);
            const auto refused = failure([&] { client.create({{}, {}, protocol::RouteQuery{id, trip.a, trip.b, "driving"}}); });
            QVERIFY2(refused.isEmpty(), qPrintable(refused));
            QVector<QPointF> wrong = planned.route.mid(0, planned.route.size() / 3 + 1);
            wrong += astray.route;
            Driver truth(wrong, 12);
            const auto first = run.route();
            QVector<QPointF> current = first;
            for (int i = 0; i < 1500 && !run.arrived(); ++i, ++steps) {
                const QPointF p = truth.next();
                trip.track.append(p);
                feed.publish(p, 12);
                QVERIFY2(settle([&] { const auto live = run.activity(); return run.arrived() || (flow.navigationTaskCount() == 0 && !live.rerouting && !live.preparing); }, 10000), qPrintable(flow.status()));
                const auto lost = failure([&] { client.feed(p, 12); });
                QVERIFY2(lost.isEmpty(), qPrintable(QStringLiteral("第 %1 步：%2").arg(i).arg(lost)));
                const auto& s = client.state;
                QCOMPARE(bool(s.position), run.matched().has_value());
                if (s.position) QVERIFY2(metres(s.position->at, *run.matched()) < 0.05 && std::abs(s.remainingDistanceMeters.value_or(-1) - run.snapshot()->remainingDistanceM.value_or(-1)) < 0.11,
                                         qPrintable(QStringLiteral("第 %1 步不同").arg(i)));
                QCOMPARE(s.status == "arrived", run.arrived());
                if (run.route() != current) {
                    current = run.route();
                    truth.follow(current);
                    ++reroutes;
                    const auto replaced = client.snapshot(0, 0, s.routeRevision + 1).route;
                    QVERIFY(replaced);
                    QCOMPARE(replaced->polyline.size(), current.size());
                }
            }
            QVERIFY2(run.arrived(), qPrintable(QStringLiteral("%1；%2 步，车辆离终点 %3 米，匹配位置离路线 %4 米，剩余 %5 米，行驶结束 %6").arg(flow.status()).arg(trip.track.size())
                .arg(metres(truth.position(), current.last())).arg(run.distanceToRouteM().value_or(-1)).arg(run.snapshot()->remainingDistanceM.value_or(-1)).arg(truth.finished())));
            client.poll();
            QCOMPARE(client.spoken(), trip.spoken);
            client.act("stop");
            trips.append(trip);
        }
        QCOMPARE(trips.size(), 4);
        qInfo().noquote() << id << trips.size() << "条路线" << steps << "步逐步相同，重算" << reroutes << "次；服务端内存" << memory("VmRSS:") << "MB，用时" << all.elapsed() / 1000. << "秒";

        // 8 个会话同时重放。
        constexpr int n = 8;
        QStringList problems[n];
        QVector<double> createMs(n), matchMs[n];
        std::atomic_int peak{0};
        std::vector<std::thread> threads;
        for (int i = 0; i < n; ++i) threads.emplace_back([&, i] {
            const auto& trip = trips[i % trips.size()];
            if (const auto e = failure([&] {
                Client c(address(), kToken);
                QElapsedTimer t; t.start();
                c.create({{}, {}, protocol::RouteQuery{id, trip.a, trip.b, "driving"}});
                createMs[i] = t.nsecsElapsed() / 1e6;
                for (const auto& p : trip.track) {
                    t.restart();
                    c.upload({{++c.sequence, c.time += 1000, p, 5., 12., {}}});
                    c.snapshot(c.sequence, 5000);
                    matchMs[i].append(t.nsecsElapsed() / 1e6);
                    for (int k = 0; k < 5000 && c.state.status != "arrived" && (c.state.processedSequence < c.sequence || c.state.rerouting); ++k) { std::this_thread::sleep_for(std::chrono::milliseconds(1)); c.snapshot(); }
                    if (i == 0) peak = std::max(int(peak), memory("VmRSS:"));
                }
                c.poll();
                if (c.state.status != "arrived") throw std::runtime_error("没有到达");
                if (c.spoken() != trip.spoken) throw std::runtime_error("播报与单独进行时不同");
                c.act("stop");
            }); !e.isEmpty()) problems[i] += e;
        });
        for (auto& t : threads) t.join();
        for (int i = 0; i < n; ++i) QVERIFY2(problems[i].isEmpty(), qPrintable(problems[i].join(";")));
        QVector<double> delays;
        for (const auto& m : matchMs) delays += m;
        std::sort(delays.begin(), delays.end());
        std::sort(createMs.begin(), createMs.end());
        QTest::qWait(1500);
        qInfo().noquote() << id << "8 个会话并发：创建（含规划）中位" << createMs[n / 2] << "最慢" << createMs.last() << "ms；上传到取得匹配位置中位" << delays[delays.size() / 2] << "P95" << delays[int(delays.size() * .95)]
                          << "最慢" << delays.last() << "ms，样本" << delays.size() << "；服务端内存最高" << peak << "MB，结束后" << memory("VmRSS:") << "MB，峰值" << memory("VmHWM:") << "MB";
    }
};

QTEST_MAIN(OnlineNavigationTests)
#include "OnlineNavigationTests.moc"
