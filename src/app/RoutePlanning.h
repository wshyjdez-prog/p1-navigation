#pragma once
// 路线规划的唯一入口：桌面程序（本地地图）和服务端（POST /routes）都调用 planRoute()。
// 同样的数据、起终点和模式总是得到同样的结果，与地图上看过哪里无关：
// 各种路线模式用同一块规划区域。标准 OSM 数据按起终点外扩 3 km 取路网（超出路网上限时用 1 km），不通时扩大到 4/8 km，
// 再退到分级路网。
#include "app/NavigationWorkflow.h"

#include <stdexcept>

namespace p1::app {

enum class RoutePlanFailure { InvalidPoints, NoRoadNearby, NoRoute, PointsTooClose, AreaTooLarge };

// what() 是可直接显示的中文说明。其他异常（取消、数据损坏）为普通 std::runtime_error。
class RoutePlanError final : public std::runtime_error {
public:
    RoutePlanError(RoutePlanFailure failure, const QString& message)
        : std::runtime_error(message.toStdString()), failure(failure) {}
    const RoutePlanFailure failure;
};

struct RoutePlanRequest {
    QPointF start, end;  // x=经度，y=纬度
    RouteMode mode = RouteMode::General;
    RouteAlgorithm algorithm = RouteAlgorithm::ContractionHierarchy;
    // 上次为同一对起终点取得的路网，可直接重用（结果相同，且算法预处理已完成）。
    struct Known {
        std::shared_ptr<const RoadNetwork> network;
        data::OsmxBounds area;
        bool tiered = false;
        double expandedToM = 0;
    };
    std::optional<Known> known;
};

// 工作线程调用；cancelled 置位后尽快抛出异常。whole 只用于 OSMX 数据（整个路网一次加载）。
WorkflowResult planRoute(const ImportResult& dataset, const std::shared_ptr<const RoadNetwork>& whole,
                         const RoutePlanRequest& request, const std::shared_ptr<std::atomic_bool>& cancelled);

}  // namespace p1::app
