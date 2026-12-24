#include "app/MapDataSource.h"

#include "app/NavigationRun.h"
#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "ui/map/TileSource.h"

namespace p1::app {

LocalMapSource::LocalMapSource(ImportResult dataset, std::shared_ptr<const RoadNetwork> network)
    : dataset_(std::move(dataset)), network_(std::move(network)) {
    info_.name = dataset_.fileName;
    info_.version = network_->version;
    info_.initialView = network_->roads->bounds();
    info_.attribution = QStringLiteral("© OpenStreetMap contributors · 本地分级地图");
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

protocol::VoiceReply LocalMapSource::understand(const QString& text, const VoiceSituation& situation, const Cancel& cancelled) const {
    auto places = placesIn(dataset_.cachePath, cancelled);
    if (!info_.places) places.unavailable = info_.limitation;
    return interpretVoiceCommand(parseVoiceCommand(text), situation, places);
}

std::shared_ptr<ui::TileSource> LocalMapSource::openTiles(const QString& cacheRoot, double density) const {
    return ui::openLocalTiles(dataset_, network_->roads, cacheRoot, density);
}

std::unique_ptr<NavigationRun> LocalMapSource::createNavigation(NavigationWorkflow* flow) const {
    return std::make_unique<LocalNavigationRun>(flow);
}

std::optional<MapDataSource::LocalData> LocalMapSource::localData() const { return LocalData{dataset_, network_->roads}; }

}  // namespace p1::app
