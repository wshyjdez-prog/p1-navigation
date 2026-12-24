#include "BatchMatching.h"
#include <QString>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace p1::app {
using algorithms::FmmPoint;
using algorithms::model::GraphData;

namespace {
void check(const algorithms::Cancellation& token) {
    if (token && token->load()) throw std::runtime_error("已取消");
}
double lengthOf(const algorithms::model::DirectedEdge& e) {
    const auto& a = e.geometry.front();
    const auto& b = e.geometry.back();
    return std::hypot(b.x_m - a.x_m, b.y_m - a.y_m);
}
// Inside the axis-aligned square of half side r around any point.
bool nearAny(const std::vector<FmmPoint>& points, double minX, double minY, double maxX, double maxY, double r) {
    return std::any_of(points.begin(), points.end(), [&](const FmmPoint& p) {
        return p.x >= minX - r && p.x <= maxX + r && p.y >= minY - r && p.y <= maxY + r;
    });
}
} // namespace

qint64 estimatedTableBytes(const GraphData& graph, int deltaM, const algorithms::Cancellation& token) {
    constexpr std::size_t samples = 400;
    constexpr double bytesPerRow = 37;  // measured 32-36: five integers and a distance
    const std::size_t count = graph.nodes.size();
    if (!count) return 0;
    std::unordered_map<std::uint64_t, std::size_t> indexOf;
    indexOf.reserve(count);
    for (std::size_t i = 0; i < count; ++i) indexOf.emplace(graph.nodes[i].id.value, i);
    std::vector<std::vector<std::pair<std::size_t, double>>> next(count);
    for (const auto& e : graph.edges)
        next[indexOf.at(e.from.value)].emplace_back(indexOf.at(e.to.value), lengthOf(e));
    constexpr double far = std::numeric_limits<double>::infinity();
    std::vector<double> distance(count, far);
    std::vector<std::size_t> reached;
    using Item = std::pair<double, std::size_t>;
    const std::size_t starts = std::min(samples, count);
    double rows = 0;
    for (std::size_t s = 0; s < starts; ++s) {
        check(token);
        const std::size_t start = s * count / starts;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        distance[start] = 0;
        reached.assign(1, start);
        queue.push({0, start});
        while (!queue.empty()) {
            const auto [d, node] = queue.top();
            queue.pop();
            if (d > distance[node]) continue;
            for (const auto& [to, metres] : next[node]) {
                const double total = d + metres;
                if (total > deltaM || total >= distance[to]) continue;
                if (distance[to] == far) reached.push_back(to);
                distance[to] = total;
                queue.push({total, to});
            }
        }
        rows += double(reached.size() - 1);
        for (const auto node : reached) distance[node] = far;
    }
    return qint64(rows * double(count) / double(starts) * bytesPerRow);
}

GraphData roadsNearTrack(const GraphData& graph, const std::vector<FmmPoint>& points, double searchRadiusM,
                         int deltaM, const algorithms::Cancellation& token) {
    double longest = 0;  // a candidate road may end this far beyond the search radius
    std::size_t seen = 0;
    for (const auto& e : graph.edges) {
        if (seen++ % 4096 == 0) check(token);
        const double length = lengthOf(e);
        if (length <= longest) continue;
        const auto& a = e.geometry.front();
        const auto& b = e.geometry.back();
        if (nearAny(points, std::min(a.x_m, b.x_m), std::min(a.y_m, b.y_m), std::max(a.x_m, b.x_m),
                    std::max(a.y_m, b.y_m), searchRadiusM)) longest = length;
    }
    const double reach = searchRadiusM + longest + deltaM / 2.0;
    GraphData out;
    out.metadata = graph.metadata;
    std::unordered_set<std::uint64_t> kept;
    for (const auto& n : graph.nodes) {
        if (seen++ % 4096 == 0) check(token);
        const auto& p = n.position;
        if (!nearAny(points, p.x_m, p.y_m, p.x_m, p.y_m, reach)) continue;
        kept.insert(n.id.value);
        out.nodes.push_back(n);
    }
    for (const auto& e : graph.edges)
        if (kept.count(e.from.value) && kept.count(e.to.value)) out.edges.push_back(e);
    return out;
}

BatchPlan planBatchMatching(const GraphData& graph, const std::vector<FmmPoint>& points, double searchRadiusM,
                            qint64 tableLimitBytes, const algorithms::Cancellation& token) {
    const auto size = [&](const GraphData& g, int delta) {  // 10 % margin; road files share the limit
        return double(estimatedTableBytes(g, delta, token)) * 1.1 + 140.0 * double(g.edges.size());
    };
    const double limit = double(tableLimitBytes);
    BatchPlan plan;
    if (size(graph, plan.ubodtDeltaM) <= limit) return plan;
    double gap = 0;
    for (std::size_t i = 1; i < points.size(); ++i)
        gap = std::max(gap, std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y));
    for (const int delta : {2000, 1500, 1000, 750, 500, 300}) {
        auto nearby = roadsNearTrack(graph, points, searchRadiusM, delta, token);
        if (nearby.edges.empty()) throw std::runtime_error("轨迹附近没有道路");
        const double bytes = size(nearby, delta);
        if (bytes > limit) continue;
        if (plan.nearby && delta < 3 * gap) return plan;  // detours between distant points need the room
        // Consecutive points must be within the threshold by road, so at least in a straight line.
        if (gap > delta)
            throw std::runtime_error(QStringLiteral("相邻轨迹点最远相距 %1 m；这里道路很密，点距需小于 %2 m，请在中间补点后重试")
                .arg(gap, 0, 'f', 0).arg(delta).toStdString());
        plan.nearby = std::move(nearby);
        plan.ubodtDeltaM = delta;
        // Half the limit takes half the time and gave the same matches on six Singapore areas.
        if (bytes <= limit / 2) return plan;
    }
    if (plan.nearby) return plan;
    throw std::runtime_error("轨迹沿线道路过密，超出一次匹配的容量，请分段匹配");
}

} // namespace p1::app
