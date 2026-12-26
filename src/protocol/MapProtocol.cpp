#include "protocol/MapProtocol.h"

#include "protocol/JsonFields.h"

#include <QJsonArray>
#include <QRegularExpression>

namespace p1::protocol {
using namespace json;
namespace {
// 用在网址和缓存目录名里，只接受安全的字符。
bool safeRevision(const QString& revision) {
    static const QRegularExpression safe(QStringLiteral("\\A[A-Za-z0-9._-]{1,64}\\z"));
    return safe.match(revision).hasMatch();
}
}  // namespace

QJsonObject tileInfoToJson(const TileInfo& info) {
    QJsonArray sizes;
    for (int s : info.sizes) sizes.append(s);
    return {{"minZoom", info.minZoom}, {"maxZoom", info.maxZoom}, {"sizes", sizes},
            {"themes", QJsonArray::fromStringList(info.themes)}, {"revision", info.revision}};
}

std::optional<TileInfo> tileInfoFromJson(const QJsonObject& json) {
    TileInfo info;
    info.revision = json.value(QLatin1String("revision")).toString();
    info.minZoom = json.value(QLatin1String("minZoom")).toInt(-1);
    info.maxZoom = json.value(QLatin1String("maxZoom")).toInt(-1);
    for (const auto& s : json.value(QLatin1String("sizes")).toArray()) if (s.toInt() > 0) info.sizes.append(s.toInt());
    for (const auto& t : json.value(QLatin1String("themes")).toArray()) info.themes.append(t.toString());
    if (!safeRevision(info.revision) || info.minZoom < 0 || info.maxZoom < info.minZoom || info.maxZoom > 24 || !info.sizes.contains(256)) return std::nullopt;
    return info;
}

QJsonObject vectorTileInfoToJson(const VectorTileInfo& info) {
    return {{"minZoom", info.minZoom}, {"maxZoom", info.maxZoom}, {"revision", info.revision}, {"attribution", info.attribution}};
}

std::optional<VectorTileInfo> vectorTileInfoFromJson(const QJsonObject& json) {
    VectorTileInfo info;
    info.revision = json.value(QLatin1String("revision")).toString();
    info.minZoom = json.value(QLatin1String("minZoom")).toInt(-1);
    info.maxZoom = json.value(QLatin1String("maxZoom")).toInt(-1);
    info.attribution = text(json, "attribution", 200);
    if (!safeRevision(info.revision) || info.minZoom < 0 || info.maxZoom < info.minZoom || info.maxZoom > 24) return std::nullopt;
    return info;
}

QByteArray poiQueryBody(const PoiQuery& q) {
    return compact({{"query", q.text.isEmpty() ? QJsonValue() : q.text}, {"category", q.category.isEmpty() ? QJsonValue() : q.category},
                    {"origin", q.origin ? QJsonValue(point(*q.origin)) : QJsonValue()}, {"limit", q.limit}});
}

QByteArray placeNamesQueryBody(QPointF origin, int limit) { return compact({{"origin", point(origin)}, {"limit", limit}}); }

bool parsePlaceNamesQuery(const QByteArray& body, QPointF* origin, int* limit, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!readPoint(o.value(QLatin1String("origin")), origin)) return wrong(problem, "origin");
    *limit = o.value(QLatin1String("limit")).toInt(-1);  // 不是整数时为 -1
    return (*limit >= 1 && *limit <= kMaxPlaceNames) || wrong(problem, "limit");
}

QByteArray placeNamesBody(const QStringList& names) { return compact({{"names", QJsonArray::fromStringList(names)}}); }

bool parsePlaceNames(const QByteArray& body, QStringList* names, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!o.value(QLatin1String("names")).isArray()) return wrong(problem, "names");
    for (const auto& value : o.value(QLatin1String("names")).toArray()) {
        const QString name = value.toString();
        if (!name.isEmpty() && name.size() <= 100 && !name.contains(QLatin1Char('\n')) && names->size() < kMaxPlaceNames) names->append(name);
    }
    return true;
}

bool parsePoiQuery(const QByteArray& body, PoiQuery* q, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    for (const char* key : {"query", "category"}) {
        const auto v = o.value(QLatin1String(key));
        if (!v.isUndefined() && !v.isNull() && !v.isString()) return wrong(problem, key);
    }
    q->text = o.value(QLatin1String("query")).toString();
    q->category = o.value(QLatin1String("category")).toString();
    const auto origin = o.value(QLatin1String("origin"));
    if (!origin.isUndefined() && !origin.isNull()) {
        QPointF p;
        if (!readPoint(origin, &p)) return wrong(problem, "origin");
        q->origin = p;
    }
    const auto limit = o.value(QLatin1String("limit"));
    if (!limit.isUndefined() && (!limit.isDouble() || limit.toDouble() != std::floor(limit.toDouble()))) return wrong(problem, "limit");
    q->limit = limit.toInt(20);
    return true;
}

QByteArray poisBody(const QVector<Poi>& pois, bool truncated) {
    QJsonArray array;
    for (const auto& p : pois) {
        QJsonObject o = point(p.at);
        o["id"] = p.id; o["name"] = p.name; o["category"] = p.category; o["kind"] = p.kind; o["kindLabel"] = p.kindLabel;
        o["distanceMeters"] = p.distanceMeters ? QJsonValue(tenth(*p.distanceMeters)) : QJsonValue();
        array.append(o);
    }
    return compact({{"pois", array}, {"truncated", truncated}});
}

bool parsePois(const QByteArray& body, QVector<Poi>* pois, bool* truncated, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!o.value(QLatin1String("pois")).isArray()) return wrong(problem, "pois");
    for (const auto& value : o.value(QLatin1String("pois")).toArray()) {
        const auto j = value.toObject();
        Poi p;
        if (!readPoint(j, &p.at)) return wrong(problem, "pois");
        p.id = text(j, "id", 64); p.name = text(j, "name", 500); p.category = text(j, "category", 200);
        p.kind = text(j, "kind", 200); p.kindLabel = text(j, "kindLabel", 200);
        if (const auto d = j.value(QLatin1String("distanceMeters")); d.isDouble()) p.distanceMeters = d.toDouble();
        pois->append(p);
    }
    if (truncated) *truncated = o.value(QLatin1String("truncated")).toBool();
    return true;
}

bool isRouteMode(const QString& mode) {
    static const QStringList known{"general", "driving", "fastest", "fewerSignals"};
    return known.contains(mode);
}

QByteArray routeQueryBody(const RouteQuery& q) {
    return compact({{"datasetId", q.datasetId}, {"origin", point(q.origin)}, {"destination", point(q.destination)},
                    {"mode", q.mode}});
}

bool parseRouteQuery(const QByteArray& body, RouteQuery* q, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    q->datasetId = o.value(QLatin1String("datasetId")).toString();
    if (q->datasetId.isEmpty()) return wrong(problem, "datasetId");
    if (!readPoint(o.value(QLatin1String("origin")), &q->origin)) return wrong(problem, "origin");
    if (!readPoint(o.value(QLatin1String("destination")), &q->destination)) return wrong(problem, "destination");
    q->mode = o.value(QLatin1String("mode")).toString();
    if (!isRouteMode(q->mode)) return wrong(problem, "mode");
    return true;
}

QJsonObject routeToJson(const RouteResult& r) {
    QJsonArray polyline, maneuvers, limits, roads, warnings;
    for (const auto& p : r.polyline) polyline.append(point(p));
    for (int i = 0; i < r.maneuvers.size(); ++i) {
        const auto& m = r.maneuvers[i];
        QJsonObject o = point(m.at);
        o["index"] = i; o["type"] = m.type; o["instruction"] = m.instruction; o["roadName"] = m.roadName;
        o["distanceFromStartMeters"] = tenth(m.distanceFromStartMeters); o["polylineIndex"] = m.polylineIndex;
        maneuvers.append(o);
    }
    for (const auto& s : r.speedLimits)
        limits.append(QJsonObject{{"fromMeters", tenth(s.fromMeters)}, {"toMeters", tenth(s.toMeters)}, {"limitKmh", s.limitKmh}, {"roadName", s.roadName}});
    for (const auto& s : r.roads)
        roads.append(QJsonObject{{"fromMeters", tenth(s.fromMeters)}, {"toMeters", tenth(s.toMeters)}, {"name", s.name},
                                 {"lanes", s.lanes > 0 ? QJsonValue(s.lanes) : QJsonValue()}, {"turnLanes", QJsonArray::fromStringList(s.turnLanes)}});
    for (const auto& w : r.warnings) warnings.append(QJsonObject{{"code", w.code}, {"message", w.message}});
    QJsonObject o{{"datasetId", r.datasetId}, {"datasetVersionCode", r.datasetVersionCode}, {"mode", r.mode},
                  {"algorithm", r.algorithm}, {"distanceMeters", tenth(r.distanceMeters)},
                  {"estimatedSeconds", r.estimatedSeconds ? QJsonValue(tenth(*r.estimatedSeconds)) : QJsonValue()},
                  {"signalJunctions", r.signalJunctions ? QJsonValue(*r.signalJunctions) : QJsonValue()}, {"polyline", polyline},
                  {"maneuvers", maneuvers}, {"speedLimits", limits}, {"roads", roads}, {"warnings", warnings}};
    if (!r.routeId.isEmpty()) {
        o["routeId"] = r.routeId;
        o["expiresAtMs"] = double(r.expiresAtMs);
    }
    return o;
}

QByteArray routeBody(const RouteResult& r) { return compact(routeToJson(r)); }

bool parseRoute(const QByteArray& body, RouteResult* r, QString* problem) {
    QJsonObject o;
    return readObject(body, &o, problem) && routeFromJson(o, r, problem);
}

bool routeFromJson(const QJsonObject& o, RouteResult* r, QString* problem) {
    r->routeId = text(o, "routeId", 64);
    r->expiresAtMs = qint64(o.value(QLatin1String("expiresAtMs")).toDouble());
    r->datasetId = text(o, "datasetId", 64);
    r->algorithm = text(o, "algorithm", 64);
    r->datasetVersionCode = o.value(QLatin1String("datasetVersionCode")).toInt();
    r->mode = text(o, "mode", 64);
    if (const auto s = o.value(QLatin1String("estimatedSeconds")); s.isDouble() && s.toDouble() >= 0) r->estimatedSeconds = s.toDouble();
    if (const auto n = o.value(QLatin1String("signalJunctions")); n.isDouble() && n.toInt(-1) >= 0) r->signalJunctions = n.toInt();
    const auto distance = o.value(QLatin1String("distanceMeters"));
    if (!distance.isDouble() || distance.toDouble() < 0) return wrong(problem, "distanceMeters");
    r->distanceMeters = distance.toDouble();
    for (const auto& value : o.value(QLatin1String("polyline")).toArray()) {
        QPointF p;
        if (!readPoint(value, &p)) return wrong(problem, "polyline");
        r->polyline.append(p);
    }
    if (r->polyline.size() < 2) return wrong(problem, "polyline");
    for (const auto& value : o.value(QLatin1String("maneuvers")).toArray()) {
        const auto j = value.toObject();
        RouteManeuver m;
        if (!readPoint(j, &m.at)) return wrong(problem, "maneuvers");
        m.type = text(j, "type", 64); m.instruction = text(j, "instruction", 500); m.roadName = text(j, "roadName", 500);
        m.distanceFromStartMeters = j.value(QLatin1String("distanceFromStartMeters")).toDouble();
        m.polylineIndex = j.value(QLatin1String("polylineIndex")).toInt();
        r->maneuvers.append(m);
    }
    for (const auto& value : o.value(QLatin1String("speedLimits")).toArray()) {
        const auto j = value.toObject();
        r->speedLimits.append({j.value(QLatin1String("fromMeters")).toDouble(), j.value(QLatin1String("toMeters")).toDouble(),
                               j.value(QLatin1String("limitKmh")).toInt(), text(j, "roadName", 500)});
    }
    for (const auto& value : o.value(QLatin1String("roads")).toArray()) {
        const auto j = value.toObject();
        RouteRoad road{j.value(QLatin1String("fromMeters")).toDouble(), j.value(QLatin1String("toMeters")).toDouble(), text(j, "name", 500),
                       j.value(QLatin1String("lanes")).toInt(), {}};
        for (const auto& lane : j.value(QLatin1String("turnLanes")).toArray()) if (road.turnLanes.size() < 32) road.turnLanes.append(lane.toString().left(100));
        r->roads.append(road);
    }
    for (const auto& value : o.value(QLatin1String("warnings")).toArray())
        r->warnings.append({text(value.toObject(), "code", 64), text(value.toObject(), "message", 1000)});
    return true;
}

}  // namespace p1::protocol
