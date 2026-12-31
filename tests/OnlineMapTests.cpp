// 在线地图：底图、搜索、规划与本地逐项比较；断线、恢复、超时、取消和错误说明；桌面窗口全流程。
// 需要跨进程的部分启动真正的 p1-map-server 程序，其余在测试进程内运行同一个 MapServer。
#include "OnlineTestSupport.h"
#include "SmallOsm.h"

#include "app/MainWindow.h"
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "app/user/OfflinePage.h"
#include "app/user/OnlinePage.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include "data/import/Sqlite.h"
#include "protocol/Protocol.h"
#include "protocol/VectorTile.h"
#include "remote/HttpPackageSource.h"
#include "remote/RemoteMap.h"
#include "server/DatasetPublisher.h"
#include "server/MapServer.h"
#include "server/PlannedRoutes.h"
#include "ui/common/MapFont.h"
#include "ui/common/Theme.h"
#include "ui/map/BuildingStore.h"
#include "ui/map/LocalTiles.h"
#include "ui/map/MapVectorTile.h"
#include "ui/map/TilePyramid.h"

#include <QAction>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTcpSocket>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>

#include <thread>

using namespace p1;
using namespace p1::test;

namespace {
QByteArray routeJson(const QString& id, QPointF a, QPointF b, bool driving = false) { return protocol::routeQueryBody({id, a, b, driving ? "driving" : "general"}); }

// 带高度的建筑：普通、带洞、抬高的裙楼，以及跨过瓦片边界的一栋。没有高度的一栋不显示。
QByteArray tallCity(int n) {
    QByteArray nodes, ways;
    int node = 1000000, way = 100000, relation = 0;
    QByteArray relations;
    const auto ring = [&](double lat, double lon, double size, const QByteArray& tags) {
        const int first = node;
        for (const auto& [dy, dx] : {std::pair{0., 0.}, {0.1, 1.}, {1., 1.}, {1., 0.}})
            nodes += "<node id=\"" + QByteArray::number(node++) + "\" lat=\"" + QByteArray::number(lat + dy * size, 'f', 7) + "\" lon=\"" + QByteArray::number(lon + dx * size, 'f', 7) + "\"/>";
        ways += "<way id=\"" + QByteArray::number(++way) + "\">";
        for (int i : {0, 1, 2, 3, 0}) ways += "<nd ref=\"" + QByteArray::number(first + i) + "\"/>";
        ways += tags + "</way>";
        return way;
    };
    const auto tag = [](const char* k, const QByteArray& v) { return QByteArray("<tag k=\"") + k + "\" v=\"" + v + "\"/>"; };
    for (int i = 0; i < 60; ++i)
        ring(30.5906 + (i / 10) * 0.0009, 114.3003 + (i % 10) * 0.00105, 0.0003 + (i % 7) * 0.00002, tag("building", "yes") + tag("height", QByteArray::number(6 + i * 2.5)) + (i % 9 == 4 ? tag("min_height", "5") : QByteArray()));
    const int outer = ring(30.5970, 114.3003, 0.0008, {}), inner = ring(30.5972, 114.3005, 0.0002, {});
    relations += "<relation id=\"" + QByteArray::number(++relation) + "\"><member type=\"way\" ref=\"" + QByteArray::number(outer) + "\" role=\"outer\"/><member type=\"way\" ref=\"" + QByteArray::number(inner)
        + "\" role=\"inner\"/>" + tag("type", "multipolygon") + tag("building", "yes") + tag("height", "33.3") + "</relation>";
    ring(30.5980, 114.3020, 0.0060, tag("building", "yes") + tag("height", "80"));  // 约 600 米见方，伸进几个瓦片
    ring(30.5990, 114.3100, 0.0004, tag("building", "yes"));
    return cityOsm(n, nodes).replace("</osm>", ways + relations + "</osm>");
}
bool sameMesh(const renderer::BuildingMesh& a, const renderer::BuildingMesh& b) {
    return a.buildings == b.buildings && a.indices == b.indices && a.vertices.size() == b.vertices.size()
        && (a.vertices.empty() || std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(renderer::MeshVertex)) == 0);
}
// 一块范围内在线与本地的 3D 建筑（逐字节）和地名；返回第一处不同。
QString compare3d(const app::MapDataSource& local, const app::MapDataSource& online, const QString& cache, QPointF centre, int radius, int* buildings, int* names) {
    const auto a = local.openBuildings(cache + "/local"), b = online.openBuildings(cache + "/online");
    a->prepare(noCancel()); b->prepare(noCancel());
    const QPoint middle = ui::buildingTileAt(ui::mapProject(centre));
    for (int dx = -radius; dx <= radius; ++dx) for (int dy = -radius; dy <= radius; ++dy) {
        const int x = middle.x() + dx, y = middle.y() + dy;
        const auto here = a->load(x, y, noCancel()), there = b->load(x, y, noCancel());
        const auto left = renderer::buildMesh(here, false), right = renderer::buildMesh(there, false);
        if (!sameMesh(left, right)) return QStringLiteral("建筑不同：%1/%2，%3 / %4 栋").arg(x).arg(y).arg(left.buildings).arg(right.buildings);
        *buildings += left.buildings;
    }
    const auto c = local.openTiles(cache + "/local", 1.0), d = online.openTiles(cache + "/online", 1.0);
    c->prepare(noCancel()); d->prepare(noCancel());
    const QPointF at = ui::mapProject(centre);
    int turned = 0;
    for (int z : {12, 15, 16, 17, 19}) {
        const double side = 1800 * ui::kTileWorldMetres / std::ldexp(256., z);
        const QRectF view(at.x() - side / 2, at.y() - side / 3, side, side / 1.5);
        auto here = c->sceneLabels(view, z, noCancel()), there = d->sceneLabels(view, z, noCancel());
        // 正好在视野边上的名称，两边的取舍可能不同。
        const double edge = 2 + side / 1000, tenth = std::max(.3, side / 1800 / 10);  // 不到 0.3 米或十分之一像素
        for (auto* list : {&here, &there}) list->removeIf([&](const ui::SceneLabel& l) { return !view.adjusted(edge, edge, -edge, -edge).contains(l.label.anchor); });
        if (here.size() != there.size()) return QStringLiteral("%1 级名称数量 %2 / %3").arg(z).arg(here.size()).arg(there.size());
        for (int i = 0; i < here.size(); ++i) {
            const auto &l = here[i].label, &r = there[i].label;
            if (l.id != r.id || l.name != r.name || l.road != r.road || (!l.road && l.kind != r.kind) || l.minZoom != r.minZoom || l.clearance != r.clearance || QLineF(l.anchor, r.anchor).length() > tenth)
                return QStringLiteral("%1 级第 %2 个名称不同：%3 / %4").arg(z).arg(i).arg(l.name, r.name);
            turned += std::abs(ui::roadLabelAngle(here[i].path, l.anchor, l.name, side / 1800) - ui::roadLabelAngle(there[i].path, r.anchor, r.name, side / 1800)) > 1.5;
            ++*names;
        }
    }
    // 弯曲程度正好在“改为水平”的界限上时，坐标取整可能改变结论。
    if (turned > *names / 200) return QStringLiteral("%1 个道路名的方向不同").arg(turned);
    return {};
}

struct Planned { bool ok = false; QVector<QPointF> route; double distance = 0; QString error; double seconds = -1; int lights = -1; };
Planned plan(const app::MapDataSource& map, QPointF a, QPointF b, app::RouteMode mode, app::RouteAlgorithm algorithm = app::RouteAlgorithm::ContractionHierarchy) {
    try {
        const auto r = map.planRoute({a, b, mode, algorithm, {}}, noCancel());
        return {true, r.route, r.distanceM, {}, r.travelSeconds, r.signalJunctions};
    } catch (const std::exception& e) { return {false, {}, 0, QString::fromUtf8(e.what())}; }
}
// 接口保留 7 位小数和 0.1 米。
QString difference(const Planned& local, const Planned& online) {
    if (local.ok != online.ok) return QStringLiteral("一方成功一方失败：%1 / %2").arg(local.error, online.error);
    if (!local.ok) return local.error == online.error ? QString() : QStringLiteral("原因不同：%1 / %2").arg(local.error, online.error);
    if (std::abs(local.distance - online.distance) > 0.051) return QStringLiteral("距离 %1 / %2").arg(local.distance).arg(online.distance);
    if (std::abs(local.seconds - online.seconds) > 0.051 || local.lights != online.lights) return QStringLiteral("用时或红绿灯 %1 秒 %2 个 / %3 秒 %4 个").arg(local.seconds).arg(local.lights).arg(online.seconds).arg(online.lights);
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
        return std::make_shared<app::LocalMapSource>(set.summary(), app::NavigationWorkflow::buildNetwork(set.roads(area)), set.hasTrafficSignals());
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
            const auto mode = app::kRouteModes[std::size_t(i % 4)];
            const auto first = plan(*small, a, b, mode), second = plan(*large, a, b, mode);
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
            const auto mode = app::kRouteModes[std::size_t(i % 4)];
            const auto here = offThread([&] { return plan(*local, a, b, mode, app::RouteAlgorithm::AStar); }), there = offThread([&] { return plan(*online, a, b, mode); });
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

    // 编码和解码互逆；任何截断或乱改都只会报错，不会越界。
    void vectorTileFormat() {
        using protocol::VectorFeature;
        protocol::VectorLayer layer{"甲", 4096, {}};
        layer.features.append({7, VectorFeature::Point, {{{-5, 9000}}}, {{"name", QStringLiteral("路")}, {"n", -3}, {"yes", true}, {"d", 0.1}, {"f", 2.5f}}});
        layer.features.append({0, VectorFeature::Line, {{{0, 0}, {10, -10}, {2000000, 3}}}, {}});
        layer.features.append({9, VectorFeature::Polygon, {{{0, 0}, {10, 0}, {10, 10}}, {{2, 1}, {4, 2}, {3, 1}}}, {{"yes", true}}});
        const auto bytes = protocol::vectorTileBody({layer, {"空", 4096, {}}});
        QVector<protocol::VectorLayer> back;
        QString problem;
        QVERIFY(protocol::parseVectorTile(bytes, &back, &problem));
        QCOMPARE(back.size(), 1);
        QCOMPARE(back[0].name, layer.name);
        QCOMPARE(back[0].features.size(), 3);
        for (int i = 0; i < 3; ++i) {
            const auto &a = layer.features[i], &b = back[0].features[i];
            QVERIFY(a.id == b.id && a.type == b.type && a.parts == b.parts && a.properties == b.properties);
        }
        back.clear();
        QVERIFY(protocol::parseVectorTile({}, &back, &problem) && back.isEmpty());
        int refused = 0;
        for (int size = 1; size < bytes.size(); ++size) { back.clear(); refused += !protocol::parseVectorTile(bytes.left(size), &back, &problem); }
        QCOMPARE(refused, bytes.size() - 1);
        QRandomGenerator random(5);
        for (int i = 0; i < 20000; ++i) {
            auto broken = bytes;
            for (int k = 0; k < 1 + i % 4; ++k) broken[random.bounded(broken.size())] = char(random.bounded(256));
            back.clear();
            protocol::parseVectorTile(broken, &back, &problem);
            try { ui::decodeMapTile(16, 1, 1, broken); } catch (const std::runtime_error&) {}
        }
    }

    // 在线 3D：建筑网格与本地逐字节相同，地名相同；断网后自动补齐，已下载的离线也能显示。
    void online3dEqualsLocal() {
        const QString file = importCity(tallCity(40));
        QVERIFY(publish(file) && start());
        const auto online = openRemote();
        QVERIFY(online && online->info().buildings3d && online->info().buildings3dAttribution.contains("3D-GloBFP"));
        const auto local = openLocal(file, {30.590, 114.300, 30.600, 114.310, true});
        int buildings = 0, names = 0;
        const QString problem = offThread([&] { return compare3d(*local, *online, dir_->filePath("tiles3d"), {114.3050, 30.5950}, 2, &buildings, &names); });
        QVERIFY2(problem.isEmpty(), qPrintable(problem));
        QCOMPARE(buildings, 62);
        QVERIFY2(names > 60, qPrintable(QString::number(names)));

        // 接口：每栋建筑只有一份 own；跨边界的在相邻瓦片中也有，供地图控件使用。
        const auto list = QJsonDocument::fromJson(send(port_, "GET", "/datasets").body).object()["datasets"].toArray()[0].toObject()["vectorTiles"].toObject();
        QCOMPARE(list["maxZoom"].toInt(), 16);
        const QByteArray version = list["revision"].toString().toUtf8();
        const QPoint middle = ui::buildingTileAt(ui::mapProject({114.3050, 30.5950}));
        const auto path = [&](int x, int y) { return "/tiles/city/16/" + QByteArray::number(x) + "/" + QByteArray::number(y) + ".mvt"; };
        int own = 0, shared = 0;
        for (int dx = -2; dx <= 2; ++dx) for (int dy = -2; dy <= 2; ++dy) {
            const auto reply = send(port_, "GET", path(middle.x() + dx, middle.y() + dy) + "?v=" + version);
            QCOMPARE(reply.status, 200);
            QVERIFY(reply.head.contains("application/vnd.mapbox-vector-tile") && reply.head.contains("immutable"));
            QVector<protocol::VectorLayer> layers;
            QVERIFY(protocol::parseVectorTile(reply.body, &layers, nullptr));
            for (const auto& layer : layers) if (layer.name == "buildings") for (const auto& f : layer.features) {
                (f.properties["own"].toBool() ? own : shared)++;
                QVERIFY(f.properties["height"].toDouble() > f.properties["min_height"].toDouble());
                // 规范要求外环顺时针（y 向下时面积为正），洞相反。
                for (int i = 0; i < f.parts.size(); ++i) {
                    double area = 0;
                    const auto& r = f.parts[i];
                    for (int k = 0, j = int(r.size()) - 1; k < r.size(); j = k++) area += double(r[j].x()) * r[k].y() - double(r[k].x()) * r[j].y();
                    QVERIFY((area > 0) == (i == 0));
                }
            }
        }
        QCOMPARE(own, 62);
        QVERIFY2(shared >= 3, qPrintable(QString::number(shared)));
        const auto tagged = send(port_, "GET", path(middle.x(), middle.y()));
        QVERIFY(tagged.head.contains("max-age=300") && tagged.head.contains("ETag"));
        const auto expect = [&](const QByteArray& where, int status, const char* code) { const auto r = send(port_, "GET", where); return r.status == status && r.code() == QLatin1String(code); };
        QVERIFY(expect("/tiles/city/17/0/0.mvt", 400, "INVALID_TILE"));
        QVERIFY(expect("/tiles/city/16/65536/0.mvt", 400, "INVALID_TILE"));
        QVERIFY(expect("/tiles/city/16/5/5.mvt", 404, "TILE_NOT_FOUND"));
        QVERIFY(expect("/tiles/none/16/5/5.mvt", 404, "DATASET_NOT_FOUND"));
        QVERIFY(expect(path(middle.x(), middle.y()) + "?v=old", 409, "DATASET_CHANGED"));
        QVERIFY(logText().contains("/tiles/{dataset}/{z}/{x}/{y}.mvt 200"));

        // 建筑仓库：断网时说明原因，恢复后自动补齐；再次断网时用磁盘上的。
        Relay relay(port_);
        const auto source = remote::HttpPackageSource::fromAddress(QStringLiteral("http://127.0.0.1:%1").arg(relay.serverPort()), {});
        offThread([&] { return source->listPackages(nullptr, nullptr).size(); });
        const auto offer = source->offer("city");
        QVERIFY(offer);
        const remote::RemoteMap far(source->client(), *offer, {114.305, 30.595});
        const auto c = ui::mapProject({114.3050, 30.5932});
        const renderer::MapCamera camera{QRectF(c.x() - 640, c.y() - 400, 1280, 800), {1280, 800}, 50, 30};
        const auto count = [&](ui::BuildingStore& store) { int n = 0; for (const auto& t : store.tiles(camera)) n += t.mesh->buildings; return store.complete() ? n : -1; };
        ui::BuildingStore store;
        QStringList said;
        connect(&store, &ui::BuildingStore::statusChanged, this, [&](const QString& t) { said += t; });
        relay.cut();
        store.setSource(far.openBuildings(dir_->filePath("relay")));
        store.tiles(camera);
        QTRY_VERIFY_WITH_TIMEOUT((count(store), said.last().contains(QStringLiteral("暂时无法加载"))), 5000);
        relay.restore();
        QTRY_VERIFY_WITH_TIMEOUT(count(store) >= 60, 12000);
        QTRY_VERIFY(said.last().isEmpty());
        relay.cut();
        ui::BuildingStore again;
        again.setSource(far.openBuildings(dir_->filePath("relay")));
        QTRY_VERIFY_WITH_TIMEOUT(count(again) >= 60, 4000);

        // 1.0.0 的服务端没有这些数据：说明原因，不能打开 3D。
        auto old = *offer;
        old.vectorTiles.reset();
        const remote::RemoteMap before(source->client(), old, {114.305, 30.595});
        QVERIFY(!before.info().buildings3d && before.info().buildings3dLimitation.contains(QStringLiteral("更新")) && !before.openBuildings(dir_->path()));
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

    // 四种路线模式在线与本地相同；服务端说明每张地图支持哪些模式。
    void everyRouteMode() {
        const QString file = importCity(threeRoads(600), "three");
        QVERIFY(publish(file));
        const QString old = importCity(threeRoads(700), "old");
        { data::detail::Db db(old); db.exec("DROP TABLE traffic_signals;"); }  // 与 2026-12-24 之前导入的文件相同
        QVERIFY(publish(old, "2026.12.24", "old"));
        QVERIFY(start());
        const auto online = openRemote();
        QVERIFY(online);
        const auto local = openLocal(file, {30.49, 114.29, 30.51, 114.33, true});
        QCOMPARE(online->info().routeModes, local->info().routeModes);
        QCOMPARE(online->info().routeModes.size(), 4);
        QVERIFY(online->info().routeModeLimitation.isEmpty());
        const QPointF a = at(0, 0), b = at(2000, 0);
        for (const auto mode : app::kRouteModes) {
            const app::RoutePlanRequest request{a, b, mode, app::RouteAlgorithm::AStar, {}};
            const auto here = offThread([&] { return local->planRoute(request, noCancel()); }), there = offThread([&] { return online->planRoute(request, noCancel()); });
            const auto problem = difference({true, here.route, here.distanceM, {}}, {true, there.route, there.distanceM, {}});
            QVERIFY2(problem.isEmpty(), qPrintable(problem));
            QCOMPARE(there.routeMode, mode);
            QCOMPARE(there.signalJunctions, here.signalJunctions);
            QVERIFY(std::abs(there.travelSeconds - here.travelSeconds) < 0.051);

            const auto raw = QJsonDocument::fromJson(send(port_, "POST", "/routes", protocol::routeQueryBody({"city", a, b, app::routeModeKey(mode)})).body).object();
            QCOMPARE(raw["mode"].toString(), app::routeModeKey(mode));
            QCOMPARE(raw["estimatedSeconds"].isNull(), mode == app::RouteMode::General);
            QCOMPARE(raw["signalJunctions"].isNull(), mode == app::RouteMode::General);
        }
        // 导航会话沿用同一种模式。
        const auto session = send(port_, "POST", "/navigation/sessions", protocol::navigationStartBody({{}, {}, protocol::RouteQuery{"city", a, b, "fewerSignals"}}));
        QCOMPARE(session.status, 201);
        const auto id = QJsonDocument::fromJson(session.body).object()["sessionId"].toString().toUtf8();
        const auto snapshot = send(port_, "GET", "/navigation/sessions/" + id + "/snapshot?knownRouteRevision=999999999");
        QCOMPARE(QJsonDocument::fromJson(snapshot.body).object()["route"].toObject()["mode"].toString(), QStringLiteral("fewerSignals"));

        // 没有红绿灯数据的地图。
        const auto older = openRemote("old");
        QVERIFY(older && !older->info().routeModes.contains(app::RouteMode::FewerSignals) && older->info().routeModeLimitation.contains(QStringLiteral("红绿灯")));
        QCOMPARE(offThread([&] { return older->planRoute({a, b, app::RouteMode::Fastest, {}, {}}, noCancel()); }).signalJunctions, -1);
        QCOMPARE(send(port_, "POST", "/routes", protocol::routeQueryBody({"old", a, b, "fewerSignals"})).code(), QStringLiteral("INVALID_REQUEST"));

        // 1.0.0 的服务端不说明支持哪些模式：只用原有的两种。
        auto list = QJsonDocument::fromJson(send(port_, "GET", "/datasets").body).object()["datasets"].toArray();
        QCOMPARE(list.size(), 2);
        auto first = list[0].toObject();
        QCOMPARE(first["routeModes"].toArray().size() + list[1].toObject()["routeModes"].toArray().size(), 7);
        first.remove("routeModes");
        QVector<protocol::DatasetOffer> offers;
        QVERIFY(protocol::parseDatasets(QJsonDocument(QJsonObject{{"datasets", QJsonArray{first}}}).toJson(), &offers, nullptr, nullptr) && offers.size() == 1);
        const remote::RemoteMap before(nullptr, offers[0], a);
        QCOMPARE(before.info().routeModes, (QVector<app::RouteMode>{app::RouteMode::General, app::RouteMode::Driving}));
        QCOMPARE(before.info().usable(app::RouteMode::FewerSignals), app::RouteMode::Driving);
        QVERIFY(before.info().routeModeLimitation.contains(QStringLiteral("服务器需要更新")));
    }
    // 换一种模式重新规划同一对起终点时，服务端不再读一次路网。
    void sameEndpointsShareTheRoads() {
        const QString file = importCity(threeRoads(600));
        const auto entry = data::ImportedDataset(file).summary();
        const QPointF a = at(0, 0), b = at(2000, 0);
        server::PlannedRoutes routes;
        const auto add = [&](const app::WorkflowResult& result) {
            auto planned = std::make_shared<server::PlannedRoute>();
            planned->datasetId = "city"; planned->revision = "r1"; planned->result = result;
            qint64 expires = 0;
            return routes.add(planned, &expires);
        };
        const auto fastest = app::planRoute(entry, nullptr, {a, b, app::RouteMode::Fastest, app::RouteAlgorithm::AStar, {}}, noCancel());
        add(fastest);
        const auto known = routes.roadsBetween("city", "r1", a, b);
        QVERIFY(known && known->network == fastest.network);
        QVERIFY(!routes.roadsBetween("city", "r2", a, b) && !routes.roadsBetween("other", "r1", a, b) && !routes.roadsBetween("city", "r1", b, a));
        const auto shared = app::planRoute(entry, nullptr, {a, b, app::RouteMode::Driving, app::RouteAlgorithm::AStar, known}, noCancel());
        const auto fresh = app::planRoute(entry, nullptr, {a, b, app::RouteMode::Driving, app::RouteAlgorithm::AStar, {}}, noCancel());
        QCOMPARE(shared.network, fastest.network);
        QCOMPARE(shared.route, fresh.route);
        auto wider = fresh;  // 扩大过范围的路网不能给其他模式用
        wider.origin = b; wider.destination = a; wider.expandedToM = 4000;
        add(wider);
        QVERIFY(!routes.roadsBetween("city", "r1", b, a));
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

    // 旧连接不通也不报错时：一次请求超时后就换新连接；等待事件的长轮询不再空等，其他请求不受影响。
    void stalledConnectionsAreReplaced() {
        QVERIFY(publish(importCity(cityOsm(10))));
        QVERIFY(start());
        Relay relay(port_);
        const auto api = remote::ApiClient::create(QStringLiteral("http://127.0.0.1:%1").arg(relay.serverPort()), {}, nullptr);
        const auto ask = [&](const QString& path, int timeoutMs, bool background = false, bool longPoll = false) {
            remote::ApiClient::Call call;
            call.path = path;
            call.timeoutMs = timeoutMs;
            call.background = background;
            call.longPoll = longPoll;
            QElapsedTimer t;
            t.start();
            try { api->request(call, nullptr); return -1LL; } catch (const remote::RemoteError&) { return t.elapsed(); }
        };
        QCOMPARE(offThread([&] {
            QThreadPool pool;  // 一次建立 6 个连接
            pool.setMaxThreadCount(6);
            std::atomic_int failed{0};
            for (int i = 0; i < 30; ++i) pool.start([&] { failed += ask(QStringLiteral("/datasets"), 5000) >= 0; });
            pool.waitForDone();
            return failed.load();
        }), 0);
        relay.stall();
        auto poll = QtConcurrent::run([&] { return ask(QStringLiteral("/health"), 20000, false, true); });
        auto other = QtConcurrent::run([&] { return ask(QStringLiteral("/health"), 4000); });
        const auto finish = qScopeGuard([&] { poll.waitForFinished(); other.waitForFinished(); });  // 中途失败也不能让它用到已释放的对象
        QTest::qWait(200);
        QVERIFY(offThread([&] { return ask(QStringLiteral("/datasets"), 1000); }) >= 1000);
        QCOMPARE(offThread([&] { return ask(QStringLiteral("/datasets"), 1000); }), -1);  // 不会再取到其他旧连接
        QTRY_VERIFY_WITH_TIMEOUT(poll.isFinished(), 1000);
        QVERIFY(poll.result() < 3000);
        QVERIFY(!other.isFinished());  // 仍按自己的时限等待
        QVERIFY(offThread([&] { return other.result(); }) >= 4000);
        // 瓦片超时也会换连接，但不打断还在下载的其他瓦片。
        relay.stall();
        QVERIFY(offThread([&] { return ask(QStringLiteral("/tiles/city/0/0/0.png"), 1000, true); }) >= 1000);
        QCOMPARE(offThread([&] { return ask(QStringLiteral("/tiles/city/0/0/0.png"), 1000, true); }), -1);
    }

    // 网络慢时瓦片只要还在收数据就继续等，否则每次都从头再来，永远取不全；其他请求仍有总时限。
    void slowTilesAreNotAbandoned() {
        QTcpServer slow;
        QVERIFY(slow.listen(QHostAddress::LocalHost));
        connect(&slow, &QTcpServer::newConnection, &slow, [&] {
            auto* socket = slow.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                if (!socket->readAll().contains("\r\n\r\n")) return;
                socket->write("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\n");
                auto* timer = new QTimer(socket);
                connect(timer, &QTimer::timeout, socket, [socket, timer, left = 10]() mutable { socket->write("x"); if (--left == 0) timer->stop(); });
                timer->start(150);
            });
        });
        const auto api = remote::ApiClient::create(QStringLiteral("127.0.0.1:%1").arg(slow.serverPort()), {}, nullptr);
        remote::ApiClient::Call call;
        call.path = QStringLiteral("/tiles/city/0/0/0.png");
        call.timeoutMs = 600;  // 收完要 1.5 秒
        const auto load = [&] { try { return api->request(call, nullptr).size(); } catch (const remote::RemoteError& e) { return e.kind == contracts::StorageErrorCode::Timeout ? -1LL : -2LL; } };
        QCOMPARE(offThread(load), -1);
        call.background = true;
        QCOMPARE(offThread(load), 10);
        QCOMPARE(offThread([&] {  // 比连接数多的瓦片要排队，排队时也不放弃
            QThreadPool pool;
            pool.setMaxThreadCount(12);
            std::atomic_int whole{0};
            for (int i = 0; i < 12; ++i) pool.start([&] { whole += load() == 10; });
            pool.waitForDone();
            return whole.load();
        }), 12);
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
        // 还没有打开地图：地图页给出去“在线地图”的按钮。
        window.findChild<QPushButton*>("emptyMapOnline")->click();
        QCOMPARE(window.currentPageId(), QStringLiteral("online"));
        auto* page = window.findChild<app::OnlinePage*>("onlinePage");
        auto* offline = window.findChild<app::OfflinePage*>("offlinePage");
        auto* open = page->findChild<QPushButton*>("onlineOpen");
        auto* list = page->findChild<QListWidget*>("onlineMapList");
        auto* status = page->findChild<QLabel*>("onlineStatus");
        const auto type = [&](const char* name, const QString& text) { page->findChild<QLineEdit*>(name)->setText(text); };
        const auto join = [&] { page->findChild<QPushButton*>("onlineConnect")->click(); return QTest::qWaitFor([&] { return !page->busy(); }, 10000); };
        QVERIFY(!open->isEnabled());
        QVERIFY(join() && status->text().contains(QStringLiteral("请先填写服务器地址")));
        type("onlineServer", address());
        type("onlineToken", QStringLiteral("wrong-token"));
        QVERIFY(join());
        QVERIFY2(status->text().contains(QStringLiteral("无法连接")) && status->text().contains(QStringLiteral("令牌")), qPrintable(status->text()));
        QVERIFY(list->count() == 0 && !open->isEnabled());
        QVERIFY(offline->findChild<QLineEdit*>("offlineSourceInput")->text().isEmpty());  // 没有连上，不带到另一页
        type("onlineToken", QLatin1String(kToken));
        QVERIFY(join());
        QCOMPARE(list->count(), 1);
        QVERIFY2(list->item(0)->text().contains(QStringLiteral("3D 城市")) && list->item(0)->text().contains(QStringLiteral("路线：")), qPrintable(list->item(0)->text()));
        QVERIFY2(open->isEnabled(), qPrintable(status->text()));  // 第一张地图已选中
        // 离线地图页填好同一台服务器，但不联网，也没有在线打开的按钮。
        QCOMPARE(offline->findChild<QLineEdit*>("offlineSourceInput")->text(), address());
        QCOMPARE(offline->findChild<QLineEdit*>("offlineToken")->text(), QLatin1String(kToken));
        QVERIFY(!offline->busy() && offline->findChild<QListWidget*>("offlineCandidateList")->count() == 0);
        for (auto* b : offline->findChildren<QPushButton*>()) QVERIFY2(!b->text().contains(QStringLiteral("在线")), qPrintable(b->text()));
        if (const QString captures = qEnvironmentVariable("P1_CAPTURE_DIR"); !captures.isEmpty()) window.grab().save(captures + "/online-page-test.png");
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
        QVERIFY(!window.findChild<QMenu*>("mapRouteAlgorithmMenu")->isEnabled());
        // 3D 图层只取决于这台电脑能不能用 OpenGL（没有 GPU 也可以），与离线地图相同。
        QCOMPARE(window.findChild<QAction*>("map3dLayer")->isEnabled(), canvas->property("openGlAvailable").toBool());
        QVERIFY(!window.findChild<QAction*>("map3dLayer")->text().contains(QStringLiteral("服务器")));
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

    // 平面底图全部由服务器画，本机只显示图片（组员 1 于 2026-12-31 确认的要求）。
    // 把服务器画好的瓦片都换成纯色，再用没有缓存的客户端打开同一处：
    // 除了比例尺和来源说明，窗口里只能有这个颜色。本机只要自己画了道路、水面或地名，就会露出来。
    void flatMapIsDrawnByTheServer() {
        QVERIFY(publish(importCity(cityOsm(40))));
        const QColor paint(255, 0, 255);
        // 每次都是新的客户端；依次看打开时的视野和放大后的视野。
        const auto look = [&](const QString& client) {
            QVector<QImage> seen;
            const auto map = openRemote(QStringLiteral("city"), kToken);
            if (!map) return seen;
            ui::Theme theme;
            app::MainWindow window(theme, nullptr, dir_->filePath(client));
            theme.apply(*qApp);
            window.resize(1280, 800);
            window.show();
            auto* page = window.findChild<QWidget*>("mapPage");
            auto* canvas = window.findChild<QWidget*>("mapRenderCanvas");
            if (auto* gpu = window.findChild<QAction*>("mapGpuRendering"); gpu->isChecked()) gpu->trigger();  // render() 看不到 OpenGL 画面
            window.setCurrentPage("map");
            window.workflow()->openMap(map);
            for (int step = 0; step < 2; ++step) {
                if (step) for (int i = 0; i < 2; ++i) QMetaObject::invokeMethod(page, "zoomIn");
                QTest::qWait(400);  // 等视野变化后的加载开始
                if (!QTest::qWaitFor([&] { return canvas->property("tilesComplete").toBool() && canvas->property("realDataset").toBool(); }, 30000)) return seen;
                QTest::qWait(200);
                QImage picture(canvas->size(), QImage::Format_RGB32);
                canvas->render(&picture, {}, {}, QWidget::DrawWindowBackground);  // 不含浮在地图上的提示条
                seen.append(picture);
            }
            return seen;
        };
        // 右下角是比例尺和来源说明，由本机写。
        const auto drawn = [&](const QImage& image) {
            const QRect corner(image.width() - 420, image.height() - 60, 420, 60);
            int other = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (!corner.contains(x, y) && image.pixel(x, y) != paint.rgb()) ++other;
            return other;
        };
        QVERIFY(startProcess(data()));
        const auto real = look(QStringLiteral("first"));
        stopProcess();
        QCOMPARE(real.size(), 2);
        int replaced = 0;
        for (QDirIterator it(dir_->filePath("server-cache"), {"*.png"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            QImage image(it.next());
            QVERIFY(!image.isNull());
            image = image.convertToFormat(QImage::Format_RGB32);
            image.fill(paint);
            QVERIFY(image.save(it.filePath(), "PNG"));
            ++replaced;
        }
        QVERIFY(replaced > 10);
        QVERIFY(startProcess(data()));
        const auto plain = look(QStringLiteral("second"));
        QCOMPARE(plain.size(), 2);
        for (int i = 0; i < 2; ++i) {
            if (const QString captures = qEnvironmentVariable("P1_CAPTURE_DIR"); !captures.isEmpty()) {
                real[i].save(captures + QStringLiteral("/server-tiles-%1.png").arg(i));
                plain[i].save(captures + QStringLiteral("/server-tiles-%1-plain.png").arg(i));
            }
            QCOMPARE(plain[i].size(), real[i].size());
            QVERIFY(drawn(real[i]) > real[i].width() * real[i].height() / 2);
            QCOMPARE(drawn(plain[i]), 0);
        }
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
                const auto to = i % 2 ? from + QPointF((random.generateDouble() - .5) * .05, (random.generateDouble() - .5) * .05) : point();
                const auto mode = app::kRouteModes[std::size_t(i / 2 % 4)];
                QElapsedTimer clock; clock.start();
                double localMs = 0;
                auto waiting = QtConcurrent::run([&] { const auto r = plan(*local, from, to, mode, app::RouteAlgorithm::AStar); localMs = clock.nsecsElapsed() / 1e6; return r; });
                const auto there = plan(*online, from, to, mode);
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
        int buildings = 0, names = 0;
        const QString different = offThread([&] { return compare3d(*local, *online, dir_->filePath("tiles3d"), c, 6, &buildings, &names); });
        QVERIFY2(different.isEmpty(), qPrintable(different));
        QVERIFY(buildings > 1000 && names > 100);
        qInfo().noquote() << id << "3D 建筑" << buildings << "栋逐字节相同，地名" << names << "个相同";
        qInfo().noquote() << id << "路线" << pairs * 2 << "对：相同" << same << "，两边都没有路线" << failedBoth << "，不同" << problems.size()
                          << "；中位/P95：在线" << percentile(routes, .5) << "/" << percentile(routes, .95) << "ms，本地" << percentile(locals, .5) << "/" << percentile(locals, .95) << "ms";
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("\n")));
        QVERIFY(same >= pairs);
    }
};

QTEST_MAIN(OnlineMapTests)
#include "OnlineMapTests.moc"
