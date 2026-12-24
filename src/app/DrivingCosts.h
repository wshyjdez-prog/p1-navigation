#pragma once
// 行车的通行时间与信号路口：“时间最短”“少红绿灯”两种路线的共用数据
// （DEC-20261224-1-route-options-01）。没有实时路况，时间是估算值。
#include "ImportTypes.h"
#include "algorithms/core/BoostAStar.h"
#include "data/osmx/OsmxDataset.h"

#include <cstdint>
#include <vector>

namespace p1::app {

// 估算车速（km/h）：标注的限速，没有标注时用该等级道路的常见限速，再乘以 kDrivingSpeedFactor。
inline constexpr double kDrivingSpeedFactor = 0.8;  // 假设值，未用实际行车数据校准
double drivingSpeedKmh(const data::RoadAttributes& road);

// 沿行车方向相距不超过这个距离的红绿灯属于同一个路口。
inline constexpr double kSignalJunctionM = 60;

// 沿这条边行驶时，终点的红绿灯是否管这个方向（traffic_signals:direction；没有标注时两个方向都管）。
// 边的编号同 OsmxDataset::edges()。
bool signalFacesEdge(const data::OsmxDataset& roads, quint32 edge);

struct DrivingCosts {
    // 下标与 RoadNetwork::graph().edges 相同；机动车不能走的边也有值，但没有意义。
    std::vector<double> seconds;
    // 1：走上这条边就进入一个新的信号路口。只有一个红绿灯、又只管一个方向的路口，反方向不算。
    std::vector<std::uint8_t> entersSignal;
    std::vector<std::int32_t> junction;      // 每个节点所属的信号路口，-1 表示不在路口内
    int signalJunctions = 0;
};
// 一条路线经过的信号路口数，等于所走各边 entersSignal 之和。
// graph 是由 roads 建立的路网（RoadNetwork::graph()）。
DrivingCosts drivingCosts(const data::OsmxDataset& roads, const algorithms::model::GraphData& graph, double junctionM = kSignalJunctionM);

// 地图数据是否记录了红绿灯；没有记录时不能规划“少红绿灯”，路口数也未知。wholeMap 只用于 OSMX（整个路网一次加载）。
bool hasTrafficSignals(const ImportResult& dataset, const data::OsmxDataset* wholeMap);

}  // namespace p1::app
