#include "server/PlannedRoutes.h"

#include <QDateTime>
#include <QRandomGenerator>

#include <algorithm>
#include <array>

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
    r.driving = route.routeMode == app::RouteMode::Driving;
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
    if (r.driving) for (const auto& s : guidance.speedLimits) if (s.kmh > 0) r.speedLimits.append({s.fromM, s.toM, s.kmh, s.roadName});
    if (!route.notice.isEmpty()) r.warnings.append({QStringLiteral("PASSES_PRIVATE_ACCESS"), route.notice});
    if (route.tiered) r.warnings.append({QStringLiteral("REDUCED_DETAIL"), QStringLiteral("远距离路线，中段只使用主干道，可能不是严格最短")});
    else if (route.expandedToM > 0) r.warnings.append({QStringLiteral("AREA_EXPANDED"), QStringLiteral("路线绕出了起终点附近区域")});
    return r;
}

void PlannedRoutes::pruneLocked(qint64 now) {
    while (!items_.empty() && (items_.front().expiresAtMs <= now || items_.size() > kMaxRoutes || (items_.size() > 1 && edges_ > kMaxEdges))) {
        edges_ -= items_.front().edges;
        items_.pop_front();
    }
}

void PlannedRoutes::prune() {
    const std::lock_guard<std::mutex> lock(mutex_);
    pruneLocked(QDateTime::currentMSecsSinceEpoch());
}

QString PlannedRoutes::add(std::shared_ptr<const PlannedRoute> route, qint64* expiresAtMs) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch(), edges = route->result.network ? route->result.network->roads->edges().size() : 0;
    Item item{newOpaqueId("r_"), now + kLifetimeMs, edges, std::move(route)};
    const QString id = item.id;
    *expiresAtMs = item.expiresAtMs;
    const std::lock_guard<std::mutex> lock(mutex_);
    edges_ += edges;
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

}  // namespace p1::server
