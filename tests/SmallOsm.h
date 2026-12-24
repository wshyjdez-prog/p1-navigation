#pragma once
// 测试用的小型 OSM 文件；位置以米为单位写在 (kLat, kLon) 附近。
#include <QByteArray>
#include <QList>
#include <QPointF>

namespace p1::test {

inline constexpr double kLat = 30.5, kLon = 114.3;
inline QPointF at(double eastM, double northM) { return {kLon + eastM * 1.04376e-5, kLat + northM * 8.99322e-6}; }


struct Osm {
    QByteArray nodes, ways;
    static QByteArray tag(const char* k, const char* v) { return QByteArray("<tag k=\"") + k + "\" v=\"" + v + "\"/>"; }
    void node(int id, double e, double n, const QByteArray& tags = {}) {
        const auto p = at(e, n);
        nodes += "<node id=\"" + QByteArray::number(id) + "\" lat=\"" + QByteArray::number(p.y(), 'f', 8) + "\" lon=\"" + QByteArray::number(p.x(), 'f', 8) + "\">" + tags + "</node>";
    }
    void way(int id, const QList<int>& refs, const QByteArray& tags) {
        ways += "<way id=\"" + QByteArray::number(id) + "\">";
        for (const int r : refs) ways += "<nd ref=\"" + QByteArray::number(r) + "\"/>";
        ways += tags + "</way>";
    }
    QByteArray text() const { return "<osm version=\"0.6\">" + nodes + ways + "</osm>"; }
};

// 三条路连接同一对起终点：中间最短但限速低；北边最快但有三个红绿灯；南边没有红绿灯，越往南越绕。
inline QByteArray threeRoads(double southM) {
    Osm o;
    const auto light = Osm::tag("highway", "traffic_signals"), fast = Osm::tag("highway", "primary") + Osm::tag("maxspeed", "60");
    o.node(1, 0, 0); o.node(2, 2000, 0);
    o.node(3, 500, 150, light); o.node(4, 1000, 300, light); o.node(5, 1500, 150, light);
    o.node(6, 1000, -southM);
    o.way(10, {1, 2}, Osm::tag("highway", "residential"));
    o.way(11, {1, 3, 4, 5, 2}, fast);
    o.way(12, {1, 6, 2}, fast);
    return o.text();
}

}  // namespace p1::test
