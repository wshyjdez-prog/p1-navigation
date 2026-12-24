// 1 号：行车的通行时间、信号路口，以及“时间最短”“少红绿灯”路线（DEC-20261224-1-route-options-01）。
#include "app/DrivingCosts.h"
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "app/guidance/RouteGuidance.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include "data/import/Sqlite.h"
#include "SmallOsm.h"

#include <QFile>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QtTest>

using namespace p1;
using algorithms::roadmodel::Profile;
using namespace test;

namespace {
// 双向分开的东西路与南北路相交，四个交叉点各有一个红绿灯；向东依次是人行横道灯、只管西行的灯。
QByteArray osm() {
    Osm o;
    const auto node = [&](int id, double e, double n, const QByteArray& tags = {}) { o.node(id, e, n, tags); };
    const auto way = [&](int id, const QList<int>& refs, const QByteArray& tags) { o.way(id, refs, tags); };
    const auto tag = Osm::tag;
    const auto light = tag("highway", "traffic_signals");
    node(1, -200, 0); node(2, 0, 0, light); node(3, 20, 0, light); node(4, 200, 0);
    node(5, -200, 20); node(6, 0, 20, light); node(7, 20, 20, light);
    node(8, 0, 200); node(9, 0, -200); node(10, 20, -200); node(11, 20, 200);
    node(12, 400, 0, tag("highway", "crossing") + tag("crossing", "traffic_signals"));
    node(13, 700, 0, light + tag("traffic_signals:direction", "backward")); node(14, 900, 0);
    node(15, 400, 100, light); node(16, 400, 200);  // 只在步道上，不是机动车的红绿灯
    const auto oneway = tag("oneway", "yes"), primary = tag("highway", "primary");
    way(20, {1, 2, 3, 4}, primary + oneway + tag("maxspeed", "60"));
    way(21, {4, 7, 6, 5}, primary + oneway);
    way(22, {8, 6, 2, 9}, tag("highway", "secondary") + oneway);
    way(23, {10, 3, 7, 11}, tag("highway", "secondary") + oneway);
    way(24, {4, 12, 13, 14}, tag("highway", "residential"));
    way(25, {15, 16}, tag("highway", "footway"));
    return o.text();
}
}  // namespace

class DrivingCostsTests : public QObject {
    Q_OBJECT
    QTemporaryDir dir_;
    std::shared_ptr<const app::RoadNetwork> network_;
    app::DrivingCosts costs_;

    // 沿最短行车路线经过的信号路口数。
    int lightsBetween(QPointF from, QPointF to) const {
        const auto a = network_->model->snap({from.y(), from.x()}, Profile::Driving, true, 30);
        const auto b = network_->model->snap({to.y(), to.x()}, Profile::Driving, false, 30);
        if (!a || !b) return -1;
        const auto path = network_->model->route(*a, *b, Profile::Driving);
        if (path.status != algorithms::RouteStatus::Success) return -1;
        int count = 0;
        for (const auto id : path.edges)
            for (std::size_t e = 0; e < network_->graph().edges.size(); ++e)
                if (network_->graph().edges[e].id == id) count += costs_.entersSignal[e];
        return count;
    }

    app::ImportResult import(const QString& name, const QByteArray& text) const {
        QFile file(dir_.filePath(name + ".osm"));
        if (!file.open(QIODevice::WriteOnly) || file.write(text) != text.size()) return {};
        file.close();
        return data::OsmImportParser(dir_.filePath("cache")).parse(file.fileName(), {}, {}, {});
    }
    static app::WorkflowResult plan(const app::ImportResult& entry, app::RouteMode mode, app::RouteAlgorithm algorithm = app::RouteAlgorithm::AStar) {
        return app::planRoute(entry, nullptr, {at(0, 0), at(2000, 0), mode, algorithm, {}}, std::make_shared<std::atomic_bool>(false));
    }
    static double northmost(const app::WorkflowResult& r) {  // 路线离起终点连线最远的一点，北为正（米）
        double most = 0;
        for (const auto& p : r.route) if (const double m = (p.y() - kLat) / 8.99322e-6; std::abs(m) > std::abs(most)) most = m;
        return most;
    }

private slots:
    void initTestCase() {
        const auto entry = import("lights", osm());
        QVERIFY2(entry.ok, qPrintable(entry.error));
        network_ = app::NavigationWorkflow::buildNetwork(data::ImportedDataset(entry.cachePath).roads({30.49, 114.29, 30.51, 114.32, true}));
        costs_ = app::drivingCosts(*network_->roads, network_->graph());
    }
    void lightsOfOneJunctionCountOnce() {
        QCOMPARE(costs_.signalJunctions, 3);  // 路口、人行横道、单向的灯；步道上的不算
        QCOMPARE(lightsBetween(at(-200, 0), at(200, 0)), 1);   // 直行经过两个交叉点
        QCOMPARE(lightsBetween(at(-200, 0), at(20, 200)), 1);  // 左转
        QCOMPARE(lightsBetween(at(-200, 0), at(0, -200)), 1);  // 右转
        QCOMPARE(lightsBetween(at(200, 0), at(400, 0)), 1);    // 人行横道
        // 距离太小时，四个交叉点是四个路口。
        QCOMPARE(app::drivingCosts(*network_->roads, network_->graph(), 5).signalJunctions, 6);
    }
    void lightFacingTheOtherWayDoesNotCount() {
        QCOMPARE(lightsBetween(at(400, 0), at(900, 0)), 0);
        QCOMPARE(lightsBetween(at(900, 0), at(400, 0)), 2);  // 该灯与人行横道
    }
    void speedComesFromTheLimitOrTheRoadClass() {
        const auto& graph = network_->graph();
        const auto& roads = *network_->roads;
        QSet<qint64> seen;
        for (std::size_t e = 0; e < graph.edges.size(); ++e) {
            const auto way = roads.edgeAt(quint32(graph.edges[e].id.value - 1)).way;
            const auto id = roads.wayAt(way).id;
            const double limit = id == 20 || id == 21 ? 60 : id == 24 ? 30 : id == 22 || id == 23 ? 50 : 0;
            if (limit == 0) continue;
            seen.insert(id);
            QVERIFY(std::abs(app::drivingSpeedKmh(roads.wayAt(way).attributes) - limit * app::kDrivingSpeedFactor) < 1e-9);
            QVERIFY(std::abs(costs_.seconds[e] - graph.edges[e].length_m * 3.6 / (limit * app::kDrivingSpeedFactor)) < 1e-9);
        }
        QCOMPARE(seen.size(), 5);
        data::RoadAttributes wrong;
        wrong.maxSpeedKmh = 5000;
        QCOMPARE(app::drivingSpeedKmh(wrong), 120 * app::kDrivingSpeedFactor);
    }
    void eachModePlansItsOwnRoute() {
        const auto entry = import("three", threeRoads(600));
        QVERIFY2(entry.ok, qPrintable(entry.error));
        const auto shortest = plan(entry, app::RouteMode::Driving), fastest = plan(entry, app::RouteMode::Fastest), few = plan(entry, app::RouteMode::FewerSignals);
        QVERIFY(std::abs(northmost(shortest)) < 1 && std::abs(northmost(fastest) - 300) < 1 && std::abs(northmost(few) + 600) < 1);
        QCOMPARE(shortest.signalJunctions, 0); QCOMPARE(fastest.signalJunctions, 3); QCOMPARE(few.signalJunctions, 0);
        // 限速 30 与 60 km/h，乘以 0.8。
        QVERIFY(std::abs(shortest.travelSeconds - 2000 / (24 / 3.6)) < 1.5);
        QVERIFY(std::abs(fastest.travelSeconds - 2 * std::hypot(1000, 300) / (48 / 3.6)) < 1.5);
        QVERIFY(std::abs(few.travelSeconds - 2 * std::hypot(1000, 600) / (48 / 3.6)) < 1.5);
        const auto any = plan(entry, app::RouteMode::General);
        QVERIFY(any.travelSeconds < 0 && any.signalJunctions < 0);  // 含步行道路，没有行车时间
        // 导航中的剩余时间与规划时一致，走到一半时剩一半。
        const auto guide = app::guidance::buildRouteGuidance(fastest.network.get(), fastest.route, app::RouteMode::Fastest);
        QVERIFY(std::abs(*app::guidance::remainingSeconds(guide, 0) - fastest.travelSeconds) < .5);
        QVERIFY(std::abs(*app::guidance::remainingSeconds(guide, guide.totalM / 2) - fastest.travelSeconds / 2) < .5);
        QCOMPARE(*app::guidance::remainingSeconds(guide, guide.totalM), 0.);
        QVERIFY(!app::guidance::remainingSeconds(app::guidance::buildRouteGuidance(any.network.get(), any.route, app::RouteMode::General), 0));
    }
    void fewerSignalsIsNotAnyDetour() {
        const auto entry = import("far", threeRoads(900));  // 南边的路用时是最快路线的 1.29 倍
        QVERIFY2(entry.ok, qPrintable(entry.error));
        const auto few = plan(entry, app::RouteMode::FewerSignals);
        QVERIFY(std::abs(northmost(few) - 300) < 1);
        QCOMPARE(few.signalJunctions, 3);
    }
    void olderMapsHaveNoSignals() {
        const auto entry = import("old", threeRoads(650));
        QVERIFY2(entry.ok, qPrintable(entry.error));
        QVERIFY(app::hasTrafficSignals(entry, nullptr));
        QVERIFY(app::LocalMapSource(entry, network_, true).info().routeModes.contains(app::RouteMode::FewerSignals));
        { data::detail::Db db(entry.cachePath); db.exec("DROP TABLE traffic_signals;"); }  // 与 2026-12-24 之前导入的文件相同
        QVERIFY(!app::hasTrafficSignals(entry, nullptr));
        QCOMPARE(plan(entry, app::RouteMode::Fastest).signalJunctions, -1);  // 未知，不是 0

        // 偏好是“少红绿灯”时，改用时间最短的路线。
        app::NavigationWorkflow flow;
        QSignalSpy done(&flow, &app::NavigationWorkflow::completed);
        flow.setRouteMode(app::RouteMode::FewerSignals);
        flow.load(entry, kLat, kLon, 3);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 1, 20000);
        QVERIFY2(done.last()[1].toBool(), qPrintable(flow.status()));
        QVERIFY(!flow.map()->info().routeModes.contains(app::RouteMode::FewerSignals) && !flow.map()->info().routeModeLimitation.isEmpty());
        flow.plan(at(0, 0), at(2000, 0));
        QTRY_COMPARE_WITH_TIMEOUT(done.count(), 2, 20000);
        QVERIFY2(done.last()[1].toBool(), qPrintable(flow.status()));
        QCOMPARE(flow.state().routeMode, app::RouteMode::Fastest);
        QCOMPARE(flow.routeMode(), app::RouteMode::FewerSignals);
        QVERIFY(std::abs(northmost(flow.state()) - 300) < 1);
    }
};

QTEST_GUILESS_MAIN(DrivingCostsTests)
#include "DrivingCostsTests.moc"
