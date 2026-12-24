#include "pal/linux/renderer/BuildingMesh.h"
#include "earcut/earcut.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace p1::renderer {
namespace {
double signedArea(const QVector<QPointF>& ring) {
    double sum = 0;
    for (int i = 0, j = int(ring.size()) - 1; i < ring.size(); j = i++)
        sum += ring[j].x() * ring[i].y() - ring[i].x() * ring[j].y();
    return sum / 2;
}
double distanceToSegment(QPointF p, QPointF a, QPointF b) {
    const QPointF d = b - a, v = p - a;
    const double length = QPointF::dotProduct(d, d);
    const double t = length > 0 ? std::clamp(QPointF::dotProduct(v, d) / length, 0., 1.) : 0;
    const QPointF e = v - d * t;
    return std::hypot(e.x(), e.y());
}
// Douglas-Peucker between two kept points.
void keep(const QVector<QPointF>& ring, int from, int to, double tolerance, std::vector<bool>& kept) {
    int worst = -1;
    double distance = tolerance;
    for (int i = from + 1; i < to; ++i) {
        const double d = distanceToSegment(ring[i], ring[from], ring[to % ring.size()]);
        if (d > distance) { distance = d; worst = i; }
    }
    if (worst < 0) return;
    kept[size_t(worst)] = true;
    keep(ring, from, worst, tolerance, kept);
    keep(ring, worst, to, tolerance, kept);
}
QVector<QPointF> simplified(const QVector<QPointF>& ring, double tolerance) {
    if (ring.size() <= 4) return ring;
    int far = 0;
    double best = -1;
    for (int i = 1; i < ring.size(); ++i) {
        const double d = std::hypot(ring[i].x() - ring[0].x(), ring[i].y() - ring[0].y());
        if (d > best) { best = d; far = i; }
    }
    std::vector<bool> kept(size_t(ring.size()), false);
    kept[0] = kept[size_t(far)] = true;
    keep(ring, 0, far, tolerance, kept);
    keep(ring, far, int(ring.size()), tolerance, kept);
    QVector<QPointF> out;
    for (int i = 0; i < ring.size(); ++i) if (kept[size_t(i)]) out.append(ring[i]);
    return out.size() >= 3 ? out : ring;
}
std::int16_t unit(double metres) {
    return std::int16_t(std::clamp(std::lround(metres / kMeshUnit), -32768L, 32767L));
}
std::uint16_t decimetres(float metres) {
    return std::uint16_t(std::clamp(std::lround(metres * 10), 0L, 65535L));
}
// Light from the south-west, fixed to the map: the walls seen when looking north are lit.
std::uint8_t wallShade(QPointF a, QPointF b) {
    const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
    // The outer ring runs counter-clockwise, so the outside is on the right.
    const double nx = (b.y() - a.y()) / length, ny = (a.x() - b.x()) / length;
    return std::uint8_t(std::lround(120 + 70 * (nx * -.55 + ny * -.835)));
}
}

BuildingMesh buildMesh(const QVector<BuildingShape>& buildings, bool simplify) {
    BuildingMesh mesh;
    std::vector<std::vector<std::array<double, 2>>> polygon;
    for (const auto& building : buildings) {
        const std::uint16_t top = decimetres(building.height), base = decimetres(building.base);
        if (top <= base) continue;
        QVector<QVector<QPointF>> rings;
        auto add = [&](QVector<QPointF> ring, bool outer) {
            if (ring.size() > 1 && ring.front() == ring.back()) ring.removeLast();
            if (simplify) ring = simplified(ring, kLodTolerance);
            // Points that fall together after rounding would make empty walls.
            QVector<QPointF> clean;
            for (const auto& p : ring)
                if (clean.isEmpty() || unit(p.x()) != unit(clean.back().x()) || unit(p.y()) != unit(clean.back().y()))
                    clean.append(p);
            while (clean.size() > 1 && unit(clean.front().x()) == unit(clean.back().x()) &&
                   unit(clean.front().y()) == unit(clean.back().y())) clean.removeLast();
            if (clean.size() < 3) return false;
            const double area = signedArea(clean);
            if (area == 0) return false;
            if ((area > 0) != outer) std::reverse(clean.begin(), clean.end());
            rings.append(std::move(clean));
            return true;
        };
        if (simplify && std::abs(signedArea(building.outer)) < 60 && building.height < 12) continue;
        if (!add(building.outer, true)) continue;
        for (const auto& hole : building.holes)
            if (!simplify || std::abs(signedArea(hole)) >= 60) add(hole, false);
        ++mesh.buildings;

        for (const auto& ring : rings) for (int i = 0; i < ring.size(); ++i) {
            const QPointF a = ring[i], b = ring[(i + 1) % ring.size()];
            const auto shade = wallShade(a, b);
            const auto first = std::uint32_t(mesh.vertices.size());
            const auto low = std::uint8_t(std::lround(shade * kBaseShade));
            mesh.vertices.push_back({unit(a.x()), unit(a.y()), base, low, 0});
            mesh.vertices.push_back({unit(b.x()), unit(b.y()), base, low, 0});
            mesh.vertices.push_back({unit(b.x()), unit(b.y()), top, shade, 0});
            mesh.vertices.push_back({unit(a.x()), unit(a.y()), top, shade, 0});
            for (std::uint32_t k : {0u, 1u, 2u, 0u, 2u, 3u}) mesh.indices.push_back(first + k);
        }
        polygon.clear();
        const auto first = std::uint32_t(mesh.vertices.size());
        for (const auto& ring : rings) {
            auto& out = polygon.emplace_back();
            for (const auto& p : ring) {
                out.push_back({p.x(), p.y()});
                mesh.vertices.push_back({unit(p.x()), unit(p.y()), top, kRoofShade, 0});
            }
        }
        // Triangulation by the open-source earcut.hpp (ISC), third_party/earcut.
        for (const auto index : mapbox::earcut<std::uint32_t>(polygon)) mesh.indices.push_back(first + index);
    }
    return mesh;
}
}
