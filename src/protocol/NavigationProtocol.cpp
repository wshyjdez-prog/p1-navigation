#include "protocol/NavigationProtocol.h"

#include "protocol/JsonFields.h"

#include <QJsonArray>
#include <QRegularExpression>

#include <array>
#include <utility>

namespace p1::protocol {
using namespace json;
using contracts::GuidanceKind;
namespace {

constexpr std::array<std::pair<GuidanceKind, const char*>, 9> kManeuvers{{
    {GuidanceKind::TurnLeft, "turnLeft"}, {GuidanceKind::TurnRight, "turnRight"}, {GuidanceKind::SlightLeft, "slightLeft"},
    {GuidanceKind::SlightRight, "slightRight"}, {GuidanceKind::SharpLeft, "sharpLeft"}, {GuidanceKind::SharpRight, "sharpRight"},
    {GuidanceKind::UTurn, "uTurn"}, {GuidanceKind::ContinueStraight, "straight"}, {GuidanceKind::ArriveDestination, "arrive"}}};

QJsonValue optional(const std::optional<double>& value, double (*round)(double) = tenth) { return value ? QJsonValue(round(*value)) : QJsonValue(); }
QJsonValue optional(const QString& value) { return value.isEmpty() ? QJsonValue() : QJsonValue(value); }
// 缺少的字段与 null 相同。
bool readOptional(const QJsonObject& o, const char* key, double low, double high, std::optional<double>* out) {
    const auto value = o.value(QLatin1String(key));
    if (value.isUndefined() || value.isNull()) return true;
    if (!value.isDouble() || !(value.toDouble() >= low && value.toDouble() <= high)) return false;
    *out = value.toDouble();
    return true;
}
bool readCount(const QJsonObject& o, const char* key, qint64* out) {
    const auto value = o.value(QLatin1String(key));
    const double number = value.toDouble(-1);
    if (!value.isDouble() || number < 0 || number > 9007199254740991.0 || number != std::floor(number)) return false;
    *out = qint64(number);
    return true;
}
bool readBool(const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toBool(); }
// 客户端自己起的编号：可省略；有就必须是短的安全字符。
bool readClientId(const QJsonObject& o, const char* key, QString* out) {
    static const QRegularExpression safe(QStringLiteral("\\A[A-Za-z0-9._-]{8,64}\\z"));
    const auto value = o.value(QLatin1String(key));
    if (value.isUndefined() || value.isNull()) return true;
    *out = value.toString();
    return safe.match(*out).hasMatch();
}

}  // namespace

QString maneuverType(GuidanceKind kind) {
    for (const auto& [k, name] : kManeuvers) if (k == kind) return QLatin1String(name);
    return QStringLiteral("other");
}

GuidanceKind maneuverKind(const QString& type) {
    for (const auto& [k, name] : kManeuvers) if (type == QLatin1String(name)) return k;
    return GuidanceKind::Unknown;
}

QByteArray navigationStartBody(const NavigationStart& start) {
    QJsonObject o{{"clientRequestId", optional(start.clientRequestId)}};
    if (!start.routeId.isEmpty()) o["routeId"] = start.routeId;
    else if (start.route) {
        const QJsonObject route = QJsonDocument::fromJson(routeQueryBody(*start.route)).object();
        for (auto it = route.begin(); it != route.end(); ++it) o.insert(it.key(), it.value());
    }
    return compact(o);
}

bool parseNavigationStart(const QByteArray& body, NavigationStart* start, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!readClientId(o, "clientRequestId", &start->clientRequestId)) return wrong(problem, "clientRequestId");
    const auto id = o.value(QLatin1String("routeId"));
    if (!id.isUndefined() && !id.isNull()) {
        start->routeId = id.toString();
        if (start->routeId.isEmpty() || start->routeId.size() > 64) return wrong(problem, "routeId");
        return true;
    }
    RouteQuery query;
    if (!parseRouteQuery(body, &query, problem)) return false;
    start->route = query;
    return true;
}

QByteArray locationUploadBody(const LocationUpload& upload) {
    QJsonArray samples;
    for (const auto& s : upload.samples) {
        QJsonObject o = point(s.at);
        o["sequence"] = double(s.sequence);
        o["timestampMs"] = double(s.timestampMs);
        o["horizontalAccuracyMeters"] = optional(s.accuracyMeters);
        o["speedMps"] = optional(s.speedMps, [](double v) { return std::round(v * 100) / 100; });
        o["bearingDegrees"] = optional(s.bearingDegrees, [](double v) { return std::fmod(tenth(v), 360.0); });
        samples.append(o);
    }
    return compact({{"source", upload.simulated ? "simulated" : "gps"}, {"samples", samples}});
}

bool parseLocationUpload(const QByteArray& body, LocationUpload* upload, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    const auto source = o.value(QLatin1String("source")).toString();
    if (source != QLatin1String("gps") && source != QLatin1String("simulated")) return wrong(problem, "source");
    upload->simulated = source == QLatin1String("simulated");
    const auto samples = o.value(QLatin1String("samples")).toArray();
    if (samples.isEmpty() || samples.size() > kMaxLocationSamples) {
        if (problem) *problem = QStringLiteral("samples 必须包含 1 到 %1 个定位点").arg(kMaxLocationSamples);
        return false;
    }
    for (const auto& value : samples) {
        const auto j = value.toObject();
        LocationSample s;
        if (!readPoint(j, &s.at)) return wrong(problem, "latitude/longitude");
        if (!readCount(j, "sequence", &s.sequence) || s.sequence < 1) return wrong(problem, "sequence");
        if (!readCount(j, "timestampMs", &s.timestampMs) || s.timestampMs < 1) return wrong(problem, "timestampMs");
        if (!readOptional(j, "horizontalAccuracyMeters", 0, 1e6, &s.accuracyMeters)) return wrong(problem, "horizontalAccuracyMeters");
        if (!readOptional(j, "speedMps", 0, 1000, &s.speedMps)) return wrong(problem, "speedMps");
        if (!readOptional(j, "bearingDegrees", 0, 360, &s.bearingDegrees)) return wrong(problem, "bearingDegrees");
        if (s.bearingDegrees && *s.bearingDegrees >= 360) s.bearingDegrees = 0;
        upload->samples.append(s);
    }
    return true;
}

QByteArray locationReceiptBody(const LocationReceipt& r) {
    return compact({{"acceptedSequence", double(r.acceptedSequence)}, {"lastEventSequence", double(r.lastEventSequence)}});
}

bool parseLocationReceipt(const QByteArray& body, LocationReceipt* r, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!readCount(o, "acceptedSequence", &r->acceptedSequence)) return wrong(problem, "acceptedSequence");
    if (!readCount(o, "lastEventSequence", &r->lastEventSequence)) return wrong(problem, "lastEventSequence");
    return true;
}

namespace {

QJsonObject stateToJson(const NavigationState& s) {
    QJsonObject o{{"sessionId", s.sessionId}, {"serverTimeMs", double(s.serverTimeMs)}, {"status", s.status}, {"message", optional(s.message)},
                  {"paused", s.paused}, {"preparing", s.preparing}, {"locationLost", s.locationLost}, {"rerouting", s.rerouting},
                  {"wrongWay", s.wrongWay}, {"deviating", s.offRouteNow}, {"source", s.simulated ? "simulated" : "gps"}, {"routeRevision", s.routeRevision},
                  {"processedSequence", double(s.processedSequence)}, {"position", QJsonValue()}, {"distanceToRouteMeters", optional(s.distanceToRouteMeters)},
                  {"remainingDistanceMeters", optional(s.remainingDistanceMeters)},
                  {"estimatedRemainingSeconds", optional(s.estimatedRemainingSeconds, std::round)}, {"nextManeuver", QJsonValue()},
                  {"lastEventSequence", double(s.lastEventSequence)}, {"route", s.route ? QJsonValue(routeToJson(*s.route)) : QJsonValue()}};
    if (s.position) {
        QJsonObject p = point(s.position->at);
        p["bearingDegrees"] = optional(s.position->bearingDegrees);
        p["speedMps"] = optional(s.position->speedMps);
        p["horizontalAccuracyMeters"] = optional(s.position->accuracyMeters);
        p["sequence"] = double(s.position->sequence);
        o["position"] = p;
    }
    if (const auto& m = s.nextManeuver)
        o["nextManeuver"] = QJsonObject{{"index", m->index}, {"type", m->type}, {"instruction", m->instruction}, {"roadName", m->roadName},
                                        {"displayText", m->displayText}, {"distanceMeters", tenth(m->distanceMeters)}};
    return o;
}

bool stateFromJson(const QJsonObject& o, NavigationState* s, QString* problem) {
    s->sessionId = text(o, "sessionId", 64);
    if (s->sessionId.isEmpty()) return wrong(problem, "sessionId");
    s->status = text(o, "status", 32);
    if (s->status.isEmpty()) return wrong(problem, "status");
    s->message = text(o, "message", 1000);
    if (!readCount(o, "serverTimeMs", &s->serverTimeMs)) return wrong(problem, "serverTimeMs");
    if (!readCount(o, "lastEventSequence", &s->lastEventSequence)) return wrong(problem, "lastEventSequence");
    if (!readCount(o, "processedSequence", &s->processedSequence)) return wrong(problem, "processedSequence");
    s->routeRevision = o.value(QLatin1String("routeRevision")).toInt(0);
    if (s->routeRevision < 1) return wrong(problem, "routeRevision");
    s->paused = readBool(o, "paused"); s->preparing = readBool(o, "preparing"); s->locationLost = readBool(o, "locationLost");
    s->rerouting = readBool(o, "rerouting"); s->wrongWay = readBool(o, "wrongWay"); s->offRouteNow = readBool(o, "deviating");
    s->simulated = o.value(QLatin1String("source")).toString() == QLatin1String("simulated");
    constexpr double far = 1e9;
    if (!readOptional(o, "distanceToRouteMeters", 0, far, &s->distanceToRouteMeters)) return wrong(problem, "distanceToRouteMeters");
    if (!readOptional(o, "remainingDistanceMeters", 0, far, &s->remainingDistanceMeters)) return wrong(problem, "remainingDistanceMeters");
    if (!readOptional(o, "estimatedRemainingSeconds", 0, far, &s->estimatedRemainingSeconds)) return wrong(problem, "estimatedRemainingSeconds");
    if (const auto value = o.value(QLatin1String("position")); value.isObject()) {
        const auto j = value.toObject();
        NavigationPosition p;
        if (!readPoint(j, &p.at) || !readCount(j, "sequence", &p.sequence) || !readOptional(j, "bearingDegrees", -360, 360, &p.bearingDegrees) ||
            !readOptional(j, "speedMps", 0, 1e4, &p.speedMps) || !readOptional(j, "horizontalAccuracyMeters", 0, 1e7, &p.accuracyMeters))
            return wrong(problem, "position");
        s->position = p;
    }
    if (const auto value = o.value(QLatin1String("nextManeuver")); value.isObject()) {
        const auto j = value.toObject();
        s->nextManeuver = NextManeuver{j.value(QLatin1String("index")).toInt(), text(j, "type", 64), text(j, "instruction", 500), text(j, "roadName", 500),
                                       text(j, "displayText", 500), j.value(QLatin1String("distanceMeters")).toDouble()};
    }
    if (const auto value = o.value(QLatin1String("route")); value.isObject()) {
        RouteResult route;
        if (!routeFromJson(value.toObject(), &route, problem)) return false;
        s->route = route;
    }
    return true;
}

}  // namespace

QByteArray navigationStateBody(const NavigationState& state) { return compact(stateToJson(state)); }

bool parseNavigationState(const QByteArray& body, NavigationState* state, QString* problem) {
    QJsonObject o;
    return readObject(body, &o, problem) && stateFromJson(o, state, problem);
}

QByteArray navigationCreatedBody(const NavigationState& state) {
    return compact({{"sessionId", state.sessionId}, {"snapshot", stateToJson(state)}});
}

bool parseNavigationCreated(const QByteArray& body, NavigationState* state, QString* problem) {
    QJsonObject o;
    return readObject(body, &o, problem) && stateFromJson(o.value(QLatin1String("snapshot")).toObject(), state, problem);
}

QByteArray navigationNoticesBody(const NavigationNotices& notices) {
    QJsonArray events;
    for (const auto& e : notices.events) {
        QJsonObject o{{"sequence", double(e.sequence)}, {"timestampMs", double(e.timestampMs)}, {"type", e.type}};
        if (!e.text.isEmpty()) o["announcement"] = QJsonObject{{"text", e.text}, {"urgent", e.urgent}, {"validForMs", e.validForMs}};
        if (e.routeRevision > 0) o["routeRevision"] = e.routeRevision;
        if (!e.message.isEmpty()) o["message"] = e.message;
        if (!e.reason.isEmpty()) o["reason"] = e.reason;
        events.append(o);
    }
    return compact({{"serverTimeMs", double(notices.serverTimeMs)}, {"events", events}, {"lastSequence", double(notices.lastSequence)}, {"missed", notices.missed}});
}

bool parseNavigationNotices(const QByteArray& body, NavigationNotices* notices, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!readCount(o, "serverTimeMs", &notices->serverTimeMs)) return wrong(problem, "serverTimeMs");
    if (!readCount(o, "lastSequence", &notices->lastSequence)) return wrong(problem, "lastSequence");
    notices->missed = readBool(o, "missed");
    if (!o.value(QLatin1String("events")).isArray()) return wrong(problem, "events");
    for (const auto& value : o.value(QLatin1String("events")).toArray()) {
        const auto j = value.toObject();
        NavigationNotice e;
        e.type = text(j, "type", 64);
        if (e.type.isEmpty() || !readCount(j, "sequence", &e.sequence) || !readCount(j, "timestampMs", &e.timestampMs)) return wrong(problem, "events");
        const auto a = j.value(QLatin1String("announcement")).toObject();
        e.text = text(a, "text", 1000);
        e.urgent = readBool(a, "urgent");
        e.validForMs = a.value(QLatin1String("validForMs")).toInt();
        e.routeRevision = j.value(QLatin1String("routeRevision")).toInt();
        e.message = text(j, "message", 1000);
        e.reason = text(j, "reason", 64);
        notices->events.append(e);
    }
    return true;
}

QByteArray navigationActionBody(const NavigationAction& a) {
    QJsonObject o{{"clientActionId", optional(a.clientActionId)}, {"action", a.action}};
    if (a.destination) o["destination"] = point(*a.destination);
    return compact(o);
}

bool parseNavigationAction(const QByteArray& body, NavigationAction* a, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!readClientId(o, "clientActionId", &a->clientActionId)) return wrong(problem, "clientActionId");
    a->action = o.value(QLatin1String("action")).toString();
    if (a->action != QLatin1String("pause") && a->action != QLatin1String("resume") && a->action != QLatin1String("reroute") && a->action != QLatin1String("stop"))
        return wrong(problem, "action");
    const auto destination = o.value(QLatin1String("destination"));
    if (!destination.isUndefined() && !destination.isNull()) {
        QPointF p;
        if (a->action != QLatin1String("reroute") || !readPoint(destination, &p)) return wrong(problem, "destination");
        a->destination = p;
    }
    return true;
}

QByteArray navigationActionResultBody(const NavigationActionResult& r) {
    return compact({{"status", r.status}, {"paused", r.paused}, {"lastEventSequence", double(r.lastEventSequence)}});
}

bool parseNavigationActionResult(const QByteArray& body, NavigationActionResult* r, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    r->status = text(o, "status", 32);
    r->paused = readBool(o, "paused");
    return readCount(o, "lastEventSequence", &r->lastEventSequence) || wrong(problem, "lastEventSequence");
}

}  // namespace p1::protocol
