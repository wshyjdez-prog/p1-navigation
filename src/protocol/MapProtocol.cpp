#include "protocol/MapProtocol.h"

#include "protocol/JsonFields.h"

#include <QJsonArray>
#include <QRegularExpression>

namespace p1::protocol {
using namespace json;
QJsonObject tileInfoToJson(const TileInfo& info) {
    QJsonArray sizes;
    for (int s : info.sizes) sizes.append(s);
    return {{"minZoom", info.minZoom}, {"maxZoom", info.maxZoom}, {"sizes", sizes},
            {"themes", QJsonArray::fromStringList(info.themes)}, {"revision", info.revision}};
}

std::optional<TileInfo> tileInfoFromJson(const QJsonObject& json) {
    static const QRegularExpression safe(QStringLiteral("\\A[A-Za-z0-9._-]{1,64}\\z"));
    TileInfo info;
    info.revision = json.value(QLatin1String("revision")).toString();
    info.minZoom = json.value(QLatin1String("minZoom")).toInt(-1);
    info.maxZoom = json.value(QLatin1String("maxZoom")).toInt(-1);
    for (const auto& s : json.value(QLatin1String("sizes")).toArray()) if (s.toInt() > 0) info.sizes.append(s.toInt());
    for (const auto& t : json.value(QLatin1String("themes")).toArray()) info.themes.append(t.toString());
    if (!safe.match(info.revision).hasMatch() || info.minZoom < 0 || info.maxZoom < info.minZoom || info.maxZoom > 24 || !info.sizes.contains(256)) return std::nullopt;
    return info;
}

QByteArray poiQueryBody(const PoiQuery& q) {
    return compact({{"query", q.text.isEmpty() ? QJsonValue() : q.text}, {"category", q.category.isEmpty() ? QJsonValue() : q.category},
                    {"origin", q.origin ? QJsonValue(point(*q.origin)) : QJsonValue()}, {"limit", q.limit}});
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

QByteArray routeQueryBody(const RouteQuery& q) {
    return compact({{"datasetId", q.datasetId}, {"origin", point(q.origin)}, {"destination", point(q.destination)},
                    {"mode", q.driving ? "driving" : "general"}});
}

bool parseRouteQuery(const QByteArray& body, RouteQuery* q, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    q->datasetId = o.value(QLatin1String("datasetId")).toString();
    if (q->datasetId.isEmpty()) return wrong(problem, "datasetId");
    if (!readPoint(o.value(QLatin1String("origin")), &q->origin)) return wrong(problem, "origin");
    if (!readPoint(o.value(QLatin1String("destination")), &q->destination)) return wrong(problem, "destination");
    const auto mode = o.value(QLatin1String("mode")).toString();
    if (mode != QLatin1String("general") && mode != QLatin1String("driving")) return wrong(problem, "mode");
    q->driving = mode == QLatin1String("driving");
    return true;
}

QJsonObject routeToJson(const RouteResult& r) {
    QJsonArray polyline, maneuvers, limits, warnings;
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
    for (const auto& w : r.warnings) warnings.append(QJsonObject{{"code", w.code}, {"message", w.message}});
    QJsonObject o{{"datasetId", r.datasetId}, {"datasetVersionCode", r.datasetVersionCode}, {"mode", r.driving ? "driving" : "general"},
                  {"algorithm", r.algorithm}, {"distanceMeters", tenth(r.distanceMeters)}, {"polyline", polyline},
                  {"maneuvers", maneuvers}, {"speedLimits", limits}, {"warnings", warnings}};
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
    r->driving = o.value(QLatin1String("mode")).toString() == QLatin1String("driving");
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
    for (const auto& value : o.value(QLatin1String("warnings")).toArray())
        r->warnings.append({text(value.toObject(), "code", 64), text(value.toObject(), "message", 1000)});
    return true;
}

}  // namespace p1::protocol
