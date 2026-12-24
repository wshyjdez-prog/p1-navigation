#include "MapVectorTile.h"

#include "TileSource.h"
#include "data/import/Sqlite.h"
#include "protocol/VectorTile.h"

#include <QHash>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <cmath>

namespace p1::ui {
using protocol::VectorFeature;
using protocol::VectorLayer;
namespace {
constexpr std::array<const char*, 4> kKinds{"landuse", "green", "water", "building"};  // 顺序同 data::MapAreaKind
static_assert(int(data::MapAreaKind::Landuse) == 0 && int(data::MapAreaKind::Green) == 1 && int(data::MapAreaKind::Water) == 2 && int(data::MapAreaKind::Building) == 3);

double tileMetres(int z) { return kTileWorldMetres / std::ldexp(1., z); }

// 首尾重复的点去掉；方向按规范统一。退化成线或点的环返回空。
QVector<QPoint> tileRing(const QVector<QPointF>& ring, bool outer) {
    const double unit = kVectorTileExtent / tileMetres(kBuildingTileZoom);
    QVector<QPoint> out;
    out.reserve(ring.size());
    for (const auto& p : ring) out.append({int(std::lround(p.x() * unit)), kVectorTileExtent - int(std::lround(p.y() * unit))});
    while (out.size() > 1 && out.front() == out.back()) out.removeLast();
    qint64 area = 0;
    for (int i = 0, j = int(out.size()) - 1; i < out.size(); j = i++) area += qint64(out[j].x()) * out[i].y() - qint64(out[i].x()) * out[j].y();
    if (out.size() < 3 || area == 0) return {};
    if ((area > 0) != outer) std::reverse(out.begin(), out.end());
    return out;
}

void appendBuildings(VectorLayer* layer, const QVector<renderer::BuildingShape>& buildings, bool own) {
    for (const auto& b : buildings) {
        VectorFeature f;
        f.type = VectorFeature::Polygon;
        if (const auto ring = tileRing(b.outer, true); !ring.isEmpty()) f.parts.append(ring); else continue;
        for (const auto& hole : b.holes) if (const auto ring = tileRing(hole, false); !ring.isEmpty()) f.parts.append(ring);
        f.properties = {{"height", b.height}, {"min_height", b.base}, {"own", own}};
        layer->features.append(std::move(f));
    }
}

QRectF boxOf(const QVector<QPointF>& ring) { return QPolygonF(ring).boundingRect(); }
}  // namespace

void readBuildingsAround(const QString& index, int x, int y, TileContent* content) {
    data::detail::Db db(index, true);
    content->own = readBuildingTile(db, x, y);
    const double side = tileMetres(kBuildingTileZoom);
    const QRectF tile(0, 0, side, side);
    // 相邻一圈就够：再远的建筑要长过 1.2 公里才会伸到这里。
    for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
        if (!dx && !dy) continue;
        const QPointF shift(dx * side, -dy * side);
        for (auto& b : readBuildingTile(db, x + dx, y + dy)) {
            if (!boxOf(b.outer).translated(shift).intersects(tile)) continue;
            for (auto& p : b.outer) p += shift;
            for (auto& hole : b.holes) for (auto& p : hole) p += shift;
            content->near.append(std::move(b));
        }
    }
}

QByteArray encodeMapTile(int z, int x, int y, const TileContent& content) {
    const auto rect = tileRect(z, x, y);
    const auto at = [&](QPointF world) {
        return QPoint(int(std::lround((world.x() - rect.left()) / rect.width() * kVectorTileExtent)), int(std::lround((rect.bottom() - world.y()) / rect.height() * kVectorTileExtent)));
    };
    VectorLayer buildings{QStringLiteral("buildings"), kVectorTileExtent, {}}, labels{QStringLiteral("labels"), kVectorTileExtent, {}}, roads{QStringLiteral("label_roads"), kVectorTileExtent, {}};
    appendBuildings(&buildings, content.own, true);
    appendBuildings(&buildings, content.near, false);
    for (const auto& [label, path] : content.labels) {
        labels.features.append({quint64(label.id), VectorFeature::Point, {{at(label.anchor)}},
                                {{"name", label.name}, {"class", label.road ? QStringLiteral("road") : QString::fromLatin1(kKinds[std::size_t(label.kind)])}, {"min_zoom", label.minZoom}, {"weight", label.clearance}}});
        if (path.size() < 2) continue;
        QVector<QPoint> line;
        for (const auto& p : path) if (const auto q = at(p); line.isEmpty() || line.back() != q) line.append(q);
        if (line.size() > 1) roads.features.append({quint64(label.id), VectorFeature::Line, {line}, {}});
    }
    return protocol::vectorTileBody({buildings, labels, roads});
}

TileContent decodeMapTile(int z, int x, int y, const QByteArray& bytes) {
    QVector<VectorLayer> layers;
    QString problem;
    if (!protocol::parseVectorTile(bytes, &layers, &problem)) throw std::runtime_error(problem.toStdString());
    TileContent content;
    const auto rect = tileRect(z, x, y);
    QHash<quint64, QVector<QPointF>> paths;
    for (const auto& layer : layers) {
        const double unit = rect.width() / layer.extent;
        const auto world = [&](QPoint p) { return QPointF(rect.left() + p.x() * unit, rect.bottom() - p.y() * unit); };
        if (layer.name == QLatin1String("buildings")) {
            // 还原到 3D 网格的格点上，与索引中的坐标相同。
            const auto ring = [&](const QVector<QPoint>& part) {
                QVector<QPointF> out;
                out.reserve(part.size());
                const auto snap = [&](int v) { return std::round(v * unit / renderer::kMeshUnit) * renderer::kMeshUnit; };
                for (const auto& p : part) out.append({snap(p.x()), snap(layer.extent - p.y())});
                return out;
            };
            for (const auto& f : layer.features) {
                if (f.type != VectorFeature::Polygon || f.parts.isEmpty() || !f.properties.value("own").toBool()) continue;
                renderer::BuildingShape b;
                b.height = f.properties.value("height").toFloat();
                b.base = f.properties.value("min_height").toFloat();
                b.outer = ring(f.parts[0]);
                for (int i = 1; i < f.parts.size(); ++i) b.holes.append(ring(f.parts[i]));
                content.own.append(std::move(b));
            }
        } else if (layer.name == QLatin1String("labels")) {
            for (const auto& f : layer.features) {
                if (f.type != VectorFeature::Point || f.parts.isEmpty() || f.parts[0].isEmpty()) continue;
                AreaLabel label;
                label.id = qint64(f.id);
                const auto kind = f.properties.value("class").toString();
                label.road = kind == QLatin1String("road");
                const auto known = std::find(kKinds.begin(), kKinds.end(), kind);
                if (known != kKinds.end()) label.kind = data::MapAreaKind(known - kKinds.begin());
                label.name = f.properties.value("name").toString();
                label.anchor = world(f.parts[0][0]);
                label.clearance = f.properties.value("weight").toDouble();
                label.minZoom = f.properties.value("min_zoom").toInt();
                if (!label.name.isEmpty()) content.labels.append({std::move(label), {}});
            }
        } else if (layer.name == QLatin1String("label_roads")) {
            for (const auto& f : layer.features) {
                if (f.type != VectorFeature::Line || f.parts.isEmpty()) continue;
                auto& path = paths[f.id];
                for (const auto& p : f.parts[0]) path.append(world(p));
            }
        }
    }
    for (auto& l : content.labels) l.path = paths.value(quint64(l.label.id));
    return content;
}

}  // namespace p1::ui
