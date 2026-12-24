#include "server/PlannedRoutes.h"

#include <QDateTime>
#include <QRandomGenerator>

#include <algorithm>
#include <array>
#include <set>

namespace p1::server {

QString newOpaqueId(const char* prefix) {
    std::array<quint32, 4> words;
    QRandomGenerator::system()->fillRange(words.data(), qsizetype(words.size()));
    const QByteArray raw(reinterpret_cast<const char*>(words.data()), sizeof words);
    return QLatin1String(prefix) + QString::fromLatin1(raw.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

protocol::RouteResult describeRoute(const QString& datasetId, int versionCode, const app::WorkflowResult& route,
                                    const app::guidance::RouteGuidance& guidance) {
    protocol::RouteResult r;
    r.datasetId = datasetId;
    r.datasetVersionCode = versionCode;
    r.mode = app::routeModeKey(route.routeMode);
    if (route.travelSeconds >= 0) r.estimatedSeconds = route.travelSeconds;
    if (route.signalJunctions >= 0) r.signalJunctions = route.signalJunctions;
    r.algorithm = route.algorithm.isEmpty() ? QStringLiteral("A*") : route.algorithm;
    r.distanceMeters = route.distanceM;
    r.polyline = route.route;
    for (const auto& m : guidance.maneuvers) {
        const QString action = app::guidance::maneuverAction(m.kind);
        if (action.isEmpty() || m.vertex < 0 || m.vertex >= r.polyline.size()) continue;
        r.maneuvers.append({protocol::maneuverType(m.kind), m.roadName.isEmpty() ? action : action + QStringLiteral("，进入") + m.roadName, m.roadName,
                            m.atM, m.vertex, r.polyline[m.vertex]});
    }
    r.maneuvers.append({QStringLiteral("arrive"), QStringLiteral("到达目的地"), {}, guidance.totalM, int(r.polyline.size()) - 1, r.polyline.last()});
    if (app::isDriving(route.routeMode)) for (const auto& s : guidance.speedLimits) if (s.kmh > 0) r.speedLimits.append({s.fromM, s.toM, s.kmh, s.roadName});
    for (const auto& s : guidance.roads) r.roads.append({s.fromM, s.toM, s.name, s.lanes, s.turnLanes});
    if (!route.notice.isEmpty()) r.warnings.append({QStringLiteral("PASSES_PRIVATE_ACCESS"), route.notice});
    if (route.tiered) r.warnings.append({QStringLiteral("REDUCED_DETAIL"), QStringLiteral("远距离路线，中段只使用主干道，可能不是最优路线")});
    else if (route.expandedToM > 0) r.warnings.append({QStringLiteral("AREA_EXPANDED"), QStringLiteral("路线绕出了起终点附近区域")});
    return r;
}

qint64 PlannedRoutes::edgesLocked() const {
    std::set<const app::RoadNetwork*> counted;
    qint64 edges = 0;
    for (const auto& item : items_)
        if (const auto* network = item.route->result.network.get(); network && counted.insert(network).second) edges += network->roads->edges().size();
    return edges;
}

void PlannedRoutes::pruneLocked(qint64 now) {
    while (!items_.empty() && (items_.front().expiresAtMs <= now || items_.size() > kMaxRoutes || (items_.size() > 1 && edgesLocked() > kMaxEdges)))
        items_.pop_front();
}

void PlannedRoutes::prune() {
    const std::lock_guard<std::mutex> lock(mutex_);
    pruneLocked(QDateTime::currentMSecsSinceEpoch());
}

QString PlannedRoutes::add(std::shared_ptr<const PlannedRoute> route, qint64* expiresAtMs) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    Item item{newOpaqueId("r_"), now + kLifetimeMs, std::move(route)};
    const QString id = item.id;
    *expiresAtMs = item.expiresAtMs;
    const std::lock_guard<std::mutex> lock(mutex_);
    items_.push_back(std::move(item));
    pruneLocked(now);
    return id;
}

std::shared_ptr<const PlannedRoute> PlannedRoutes::find(const QString& id) {
    const std::lock_guard<std::mutex> lock(mutex_);
    pruneLocked(QDateTime::currentMSecsSinceEpoch());
    const auto it = std::find_if(items_.begin(), items_.end(), [&](const Item& i) { return i.id == id; });
    return it == items_.end() ? nullptr : it->route;
}

std::optional<app::RoutePlanRequest::Known> PlannedRoutes::roadsBetween(const QString& datasetId, const QString& revision, QPointF start, QPointF end) {
    const std::lock_guard<std::mutex> lock(mutex_);
    pruneLocked(QDateTime::currentMSecsSinceEpoch());
    for (auto it = items_.rbegin(); it != items_.rend(); ++it) {
        const auto& r = it->route->result;
        if (it->route->datasetId == datasetId && it->route->revision == revision && r.network && r.origin == start && r.destination == end && !r.tiered && r.expandedToM == 0)
            return app::RoutePlanRequest::Known{r.network, r.loadedArea, false, 0};
    }
    return std::nullopt;
}

}  // namespace p1::server
