#include "protocol/VoiceProtocol.h"

#include "protocol/JsonFields.h"

#include <QJsonArray>

namespace p1::protocol {
using namespace json;
namespace {

struct ActionInfo { VoiceActionType type; const char* name; const char* textField; const char* flagField; };
constexpr ActionInfo kActions[] = {
    {VoiceActionType::SetStart, "setStart", nullptr, nullptr},
    {VoiceActionType::SetDestination, "setDestination", nullptr, nullptr},
    {VoiceActionType::PlanRoute, "planRoute", nullptr, nullptr},
    {VoiceActionType::StartNavigation, "startNavigation", nullptr, nullptr},
    {VoiceActionType::NavigationAction, "navigationAction", "action", nullptr},
    {VoiceActionType::ClearRoute, "clearRoute", nullptr, nullptr},
    {VoiceActionType::ShowRouteOverview, "showRouteOverview", nullptr, nullptr},
    {VoiceActionType::SetRouteMode, "setRouteMode", nullptr, nullptr},  // mode 是字符串，单独处理
    {VoiceActionType::SetTheme, "setTheme", nullptr, "dark"},
    {VoiceActionType::SetVoiceGuidance, "setVoiceGuidance", nullptr, "enabled"},
    {VoiceActionType::Zoom, "zoom", nullptr, "in"},
    {VoiceActionType::LocateMe, "locateMe", nullptr, "asStart"},
    {VoiceActionType::SaveFavorite, "saveFavorite", "name", nullptr},
    {VoiceActionType::SpeakRemaining, "speakRemaining", nullptr, nullptr},
};
const char* modeName(bool driving) { return driving ? "driving" : "general"; }
bool usesCandidate(VoiceActionType type) { return type == VoiceActionType::SetStart || type == VoiceActionType::SetDestination; }

QJsonValue optionalPoint(const std::optional<QPointF>& p) { return p ? QJsonValue(point(*p)) : QJsonValue(); }
bool absent(const QJsonValue& v) { return v.isUndefined() || v.isNull(); }
QJsonValue speechToJson(const std::optional<VoiceSpeech>& s) {
    return s ? QJsonValue(QJsonObject{{"text", s->text}, {"urgent", s->urgent}}) : QJsonValue();
}
std::optional<VoiceSpeech> speechFromJson(const QJsonValue& value) {
    const auto o = value.toObject();
    const QString spoken = text(o, "text", 2000);
    if (spoken.isEmpty()) return std::nullopt;
    return VoiceSpeech{spoken, o.value(QLatin1String("urgent")).toBool()};
}

}  // namespace

QByteArray voiceQueryBody(const VoiceQuery& q) {
    return compact({{"text", q.text}, {"alternatives", QJsonArray::fromStringList(q.alternatives)}, {"datasetId", q.datasetId}, {"sessionId", q.sessionId.isEmpty() ? QJsonValue() : q.sessionId},
                    {"mode", modeName(q.driving)}, {"position", optionalPoint(q.position)}, {"start", optionalPoint(q.start)},
                    {"destination", optionalPoint(q.destination)}, {"viewCenter", optionalPoint(q.viewCenter)}});
}

bool parseVoiceQuery(const QByteArray& body, VoiceQuery* q, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    const auto said = o.value(QLatin1String("text"));
    if (!said.isString()) return wrong(problem, "text");
    q->text = said.toString();
    if (q->text.trimmed().isEmpty() || q->text.size() > kMaxVoiceTextLength) {
        if (problem) *problem = QStringLiteral("text 必须是 1 到 %1 个字符").arg(kMaxVoiceTextLength);
        return false;
    }
    if (const auto more = o.value(QLatin1String("alternatives")); !absent(more)) {
        if (!more.isArray() || more.toArray().size() > kMaxVoiceAlternatives) return wrong(problem, "alternatives");
        for (const auto& value : more.toArray()) {
            const QString text = value.toString();
            if (text.trimmed().isEmpty() || text.size() > kMaxVoiceTextLength) return wrong(problem, "alternatives");
            q->alternatives.append(text);
        }
    }
    q->datasetId = o.value(QLatin1String("datasetId")).toString();
    if (q->datasetId.isEmpty()) return wrong(problem, "datasetId");
    if (const auto id = o.value(QLatin1String("sessionId")); !absent(id)) {
        q->sessionId = id.toString();
        if (q->sessionId.isEmpty() || q->sessionId.size() > 64) return wrong(problem, "sessionId");
    }
    if (const auto mode = o.value(QLatin1String("mode")); !absent(mode)) {
        if (mode.toString() != QLatin1String("driving") && mode.toString() != QLatin1String("general")) return wrong(problem, "mode");
        q->driving = mode.toString() == QLatin1String("driving");
    }
    for (const auto& [key, target] : {std::pair{"position", &q->position}, {"start", &q->start}, {"destination", &q->destination}, {"viewCenter", &q->viewCenter}}) {
        const auto value = o.value(QLatin1String(key));
        if (absent(value)) continue;
        QPointF p;
        if (!readPoint(value, &p)) return wrong(problem, key);
        *target = p;
    }
    return true;
}

QByteArray voiceReplyBody(const VoiceReply& r) {
    QJsonArray candidates, actions;
    for (const auto& c : r.candidates) {
        QJsonObject o = point(c.at);
        o["name"] = c.name;
        o["kindLabel"] = c.kindLabel;
        o["distanceMeters"] = c.distanceMeters ? QJsonValue(tenth(*c.distanceMeters)) : QJsonValue();
        candidates.append(o);
    }
    for (const auto& a : r.actions) {
        QJsonObject o;
        for (const auto& info : kActions) {
            if (info.type != a.type) continue;
            o["type"] = QLatin1String(info.name);
            if (info.textField) o[QLatin1String(info.textField)] = a.text.isEmpty() ? QJsonValue() : QJsonValue(a.text);
            if (info.flagField) o[QLatin1String(info.flagField)] = a.on;
        }
        if (usesCandidate(a.type)) o["candidateIndex"] = a.candidateIndex;
        if (a.type == VoiceActionType::SetRouteMode) o["mode"] = modeName(a.on);
        actions.append(o);
    }
    QJsonObject arguments;
    if (!r.argument.isEmpty()) arguments[r.intent == QLatin1String("saveFavorite") ? "name" : "place"] = r.argument;
    return compact({{"understood", r.understood}, {"intent", r.intent.isEmpty() ? QJsonValue() : r.intent}, {"intentName", r.intentName},
                    {"arguments", arguments}, {"candidates", candidates}, {"needsConfirmation", r.needsConfirmation},
                    {"confirmationPrompt", r.confirmationPrompt.isEmpty() ? QJsonValue() : r.confirmationPrompt},
                    {"speech", speechToJson(r.speech)}, {"speechOnConfirm", speechToJson(r.speechOnConfirm)}, {"actions", actions}});
}

bool parseVoiceReply(const QByteArray& body, VoiceReply* r, QString* problem) {
    QJsonObject o;
    if (!readObject(body, &o, problem)) return false;
    if (!o.value(QLatin1String("understood")).isBool()) return wrong(problem, "understood");
    r->understood = o.value(QLatin1String("understood")).toBool();
    r->intent = text(o, "intent", 64);
    r->intentName = text(o, "intentName", 200);
    const auto arguments = o.value(QLatin1String("arguments")).toObject();
    r->argument = text(arguments, r->intent == QLatin1String("saveFavorite") ? "name" : "place", kMaxVoiceTextLength);
    for (const auto& value : o.value(QLatin1String("candidates")).toArray()) {
        const auto j = value.toObject();
        VoiceCandidate c;
        if (!readPoint(j, &c.at)) return wrong(problem, "candidates");
        c.name = text(j, "name", 500);
        c.kindLabel = text(j, "kindLabel", 200);
        if (const auto d = j.value(QLatin1String("distanceMeters")); d.isDouble()) c.distanceMeters = d.toDouble();
        r->candidates.append(c);
    }
    r->needsConfirmation = o.value(QLatin1String("needsConfirmation")).toBool();
    r->confirmationPrompt = text(o, "confirmationPrompt", 1000);
    if (r->needsConfirmation && r->confirmationPrompt.isEmpty()) return wrong(problem, "confirmationPrompt");
    r->speech = speechFromJson(o.value(QLatin1String("speech")));
    r->speechOnConfirm = speechFromJson(o.value(QLatin1String("speechOnConfirm")));
    for (const auto& value : o.value(QLatin1String("actions")).toArray()) {
        const auto j = value.toObject();
        const QString type = j.value(QLatin1String("type")).toString();
        const ActionInfo* known = nullptr;
        for (const auto& info : kActions) if (type == QLatin1String(info.name)) known = &info;
        if (!known) {
            if (problem) *problem = QStringLiteral("服务器要求的操作 %1 需要更新本程序").arg(type.left(64));
            return false;
        }
        VoiceAction a{known->type, -1, {}, false};
        if (known->textField) a.text = text(j, known->textField, kMaxVoiceTextLength);
        if (known->flagField) a.on = j.value(QLatin1String(known->flagField)).toBool();
        if (a.type == VoiceActionType::SetRouteMode) a.on = j.value(QLatin1String("mode")).toString() == QLatin1String("driving");
        if (usesCandidate(a.type)) {
            a.candidateIndex = j.value(QLatin1String("candidateIndex")).toInt(-1);
            if (a.candidateIndex < 0 || a.candidateIndex >= r->candidates.size()) return wrong(problem, "candidateIndex");
        }
        r->actions.append(a);
    }
    return true;
}

}  // namespace p1::protocol
