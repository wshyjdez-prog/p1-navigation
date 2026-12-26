#include "app/MapDataSource.h"

#include "app/NavigationRun.h"
#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "app/guidance/RouteGuidance.h"
#include "app/voice/VoiceSound.h"
#include "ui/map/BuildingIndex.h"
#include "ui/map/LocalTiles.h"

namespace p1::app {

RouteMode MapInfo::usable(RouteMode mode) const {
    if (routeModes.contains(mode)) return mode;
    return isDriving(mode) && routeModes.contains(RouteMode::Fastest) ? RouteMode::Fastest : isDriving(mode) ? RouteMode::Driving : RouteMode::General;
}

guidance::RouteGuidance MapDataSource::describe(const WorkflowResult& r) const {
    return r.guidance ? *r.guidance : guidance::buildRouteGuidance(r.network.get(), r.route, r.routeMode);
}

LocalMapSource::LocalMapSource(ImportResult dataset, std::shared_ptr<const RoadNetwork> network, bool trafficSignals)
    : dataset_(std::move(dataset)), network_(std::move(network)) {
    info_.name = dataset_.fileName;
    info_.version = network_->version;
    info_.initialView = network_->roads->bounds();
    info_.attribution = QStringLiteral("© OpenStreetMap contributors · 本地分级地图");
    info_.buildings3dAttribution = QString::fromUtf8(ui::kBuildingAttribution);
    if (!trafficSignals) {
        info_.routeModes.removeAll(RouteMode::FewerSignals);
        info_.routeModeLimitation = QStringLiteral("这张地图没有红绿灯数据，重新导入后可用“少红绿灯”");
    }
    if (dataset_.sourceFormat == QLatin1String("osmx")) {
        info_.places = false;
        info_.limitation = QStringLiteral("当前数据集没有兴趣点数据（仅标准 OSM 导入提供）");
    }
}

WorkflowResult LocalMapSource::planRoute(const RoutePlanRequest& request, const Cancel& cancelled) const {
    return app::planRoute(dataset_, network_, request, cancelled);
}

QVector<data::PoiHit> LocalMapSource::searchPlaces(const QString& text, QPointF origin, int limit, const Cancel& cancelled) const {
    return data::searchNearestPois(dataset_.cachePath, text, origin.y(), origin.x(), limit, nullptr, cancelled);
}

QStringList LocalMapSource::placeNames(QPointF origin, int limit, const Cancel& cancelled) const {
    return PlaceNames::of(dataset_.cachePath, cancelled)->nearest(origin, limit);
}

protocol::VoiceReply LocalMapSource::understand(const QStringList& heard, const VoiceSituation& situation, const Cancel& cancelled) const {
    auto places = placesIn(dataset_.cachePath, cancelled);
    if (!info_.places) places.unavailable = info_.limitation;
    return interpretHeard(heard, situation, places);
}

std::shared_ptr<ui::TileSource> LocalMapSource::openTiles(const QString& cacheRoot, double density) const {
    return ui::openLocalTiles(dataset_, network_->roads, cacheRoot, density);
}

std::shared_ptr<ui::BuildingSource> LocalMapSource::openBuildings(const QString& cacheRoot) const {
    return std::make_shared<ui::LocalBuildings>(dataset_, network_->roads, ui::tileCacheDirectory(dataset_, cacheRoot));
}

std::unique_ptr<NavigationRun> LocalMapSource::createNavigation(NavigationWorkflow* flow) const {
    return std::make_unique<LocalNavigationRun>(flow);
}

std::optional<MapDataSource::LocalData> LocalMapSource::localData() const { return LocalData{dataset_, network_->roads}; }

}  // namespace p1::app
