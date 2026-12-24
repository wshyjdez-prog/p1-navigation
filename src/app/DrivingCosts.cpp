#include "DrivingCosts.h"

#include "RoutingProfile.h"
#include "contracts/ImportedDataset.h"

#include <algorithm>
#include <numeric>
#include <queue>
#include <unordered_map>

namespace p1::app {
namespace {
using data::RoadClass;
// 常见限速：湖北数据中已标注限速的道路按等级取中位数（2026-12-24 统计）；该等级没有标注的取相近等级。
double usualLimitKmh(RoadClass c) {
    switch (c) {
    case RoadClass::Motorway: return 100;
    case RoadClass::MotorwayLink: return 60;
    case RoadClass::Trunk: return 70;
    case RoadClass::TrunkLink: return 40;
    case RoadClass::Primary: return 60;
    case RoadClass::PrimaryLink: return 40;
    case RoadClass::Secondary: return 50;
    case RoadClass::SecondaryLink: return 30;
    case RoadClass::Tertiary: case RoadClass::TertiaryLink: return 40;
    case RoadClass::Unclassified: case RoadClass::Residential: return 30;
    case RoadClass::LivingStreet: return 20;
    default: return 20;  // 内部道路、土路、轮渡等
    }
}
}  // namespace

double drivingSpeedKmh(const data::RoadAttributes& road) {
    // 个别标注明显有误（例如 0 或上千）：限制在合理范围内。
    const double limit = road.maxSpeedKmh ? double(road.maxSpeedKmh) : usualLimitKmh(road.roadClass);
    return std::clamp(limit, 5.0, 120.0) * kDrivingSpeedFactor;
}

bool signalFacesEdge(const data::OsmxDataset& roads, quint32 index) {
    const auto& edge = roads.edgeAt(index);
    const auto direction = roads.nodeTag(edge.to, u"traffic_signals:direction").value_or(QString());
    if (direction != u"forward" && direction != u"backward") return true;
    const bool forward = roads.wayNodePool()[int(roads.wayAt(edge.way).refFirst + edge.segment)] == edge.from;
    return forward == (direction == u"forward");
}

bool hasTrafficSignals(const ImportResult& dataset, const data::OsmxDataset* wholeMap) {
    if (dataset.sourceFormat != QLatin1String("osmx")) return data::ImportedDataset(dataset.cachePath).hasTrafficSignals();
    if (wholeMap)
        for (quint32 node = 0; node < wholeMap->nodeCount(); ++node)
            if (data::isTrafficSignal(*wholeMap, node)) return true;
    return false;
}

DrivingCosts drivingCosts(const data::OsmxDataset& roads, const algorithms::model::GraphData& graph, double junctionM) {
    const auto edgeCount = graph.edges.size(), nodeCount = graph.nodes.size();
    const auto from = [&](std::size_t e) { return std::uint32_t(graph.edges[e].from.value - 1); };
    const auto to = [&](std::size_t e) { return std::uint32_t(graph.edges[e].to.value - 1); };

    DrivingCosts costs;
    costs.seconds.resize(edgeCount);
    costs.entersSignal.assign(edgeCount, 0);
    costs.junction.assign(nodeCount, -1);
    std::vector<signed char> carWay(roads.wayCount(), -1);
    std::vector<std::uint8_t> car(edgeCount);
    std::vector<std::uint32_t> first(nodeCount + 1, 0), out;  // 机动车可走的边，按起点排列
    for (std::size_t e = 0; e < edgeCount; ++e) {
        const auto way = roads.edgeAt(quint32(graph.edges[e].id.value - 1)).way;
        costs.seconds[e] = graph.edges[e].length_m * 3.6 / drivingSpeedKmh(roads.wayAt(way).attributes);
        if (carWay[way] < 0) carWay[way] = carAllowed(roads, way);
        if ((car[e] = carWay[way])) ++first[from(e) + 1];
    }
    std::partial_sum(first.begin(), first.end(), first.begin());
    out.resize(first.back());
    auto next = first;
    for (std::uint32_t e = 0; e < edgeCount; ++e)
        if (car[e]) out[next[from(e)]++] = e;

    std::vector<std::uint8_t> signal(nodeCount, 0);
    std::vector<std::uint32_t> lights;
    for (std::size_t e = 0; e < edgeCount; ++e)
        for (const auto v : {from(e), to(e)})
            if (car[e] && !signal[v] && data::isTrafficSignal(roads, v)) { signal[v] = 1; lights.push_back(v); }

    // 从每个红绿灯沿行车方向找 junctionM 以内的其他红绿灯：它们与中间经过的节点同属一个路口。
    std::vector<std::int32_t> group(nodeCount, -1);
    const auto root = [&](std::int32_t v) {
        while (group[std::size_t(v)] != v) v = group[std::size_t(v)] = group[std::size_t(group[std::size_t(v)])];
        return v;
    };
    const auto join = [&](std::uint32_t a, std::uint32_t b) {
        for (const auto v : {a, b}) if (group[v] < 0) group[v] = std::int32_t(v);
        group[std::size_t(root(std::int32_t(b)))] = root(std::int32_t(a));
    };
    struct Reached { double metres; std::uint32_t previous; };
    using Item = std::pair<double, std::uint32_t>;
    for (const auto start : lights) {
        join(start, start);
        std::unordered_map<std::uint32_t, Reached> reached{{start, {0, start}}};
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
        queue.push({0, start});
        while (!queue.empty()) {
            const auto [metres, v] = queue.top();
            queue.pop();
            if (metres > reached.at(v).metres) continue;
            if (signal[v] && v != start) {
                for (auto at = v; at != start; at = reached.at(at).previous) join(start, at);
                continue;  // 更远的由这个红绿灯自己继续找
            }
            for (auto i = first[v]; i < first[v + 1]; ++i) {
                const double total = metres + graph.edges[out[i]].length_m;
                if (total > junctionM) continue;
                const auto [it, added] = reached.try_emplace(to(out[i]), Reached{total, v});
                if (!added && it->second.metres <= total) continue;
                it->second = {total, v};
                queue.push({total, to(out[i])});
            }
        }
    }
    std::unordered_map<std::int32_t, std::int32_t> number;
    for (std::size_t v = 0; v < nodeCount; ++v)
        if (group[v] >= 0) costs.junction[v] = number.try_emplace(root(std::int32_t(v)), std::int32_t(number.size())).first->second;
    costs.signalJunctions = int(number.size());
    std::vector<int> size(number.size());
    for (const auto v : lights) ++size[std::size_t(costs.junction[v])];
    for (std::size_t e = 0; e < edgeCount; ++e) {
        const auto junction = costs.junction[to(e)];
        costs.entersSignal[e] = car[e] && junction >= 0 && junction != costs.junction[from(e)] &&
            (size[std::size_t(junction)] > 1 || signalFacesEdge(roads, quint32(graph.edges[e].id.value - 1)));
    }
    return costs;
}

}  // namespace p1::app
