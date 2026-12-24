#include "external/g5/HmmMatcher.h"
#include <boost/geometry.hpp>
#include <boost/geometry/index/rtree.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace p1::algorithms::g5 {
namespace {
namespace bg = boost::geometry;
namespace bgi = boost::geometry::index;
using Point = bg::model::point<double, 2, bg::cs::cartesian>;
using Box = bg::model::box<Point>;
using Value = std::pair<Box, std::pair<std::uint32_t, std::uint32_t>>;  // road, segment

constexpr double pi = 3.14159265358979323846;
constexpr double logFloor = -1e9;
constexpr double halfLog2Pi = 0.91893853320467274178;
constexpr double clampEpsilonM = 0.01;
constexpr double tieM = 1.0;            // closer than this: direction decides
constexpr double headingToleranceDeg = 90.0;
constexpr double infinity = std::numeric_limits<double>::infinity();

double bearing(double dx, double dy) {
    const double deg = std::atan2(dx, dy) * 180.0 / pi;
    return deg < 0 ? deg + 360.0 : deg;
}
double angleBetween(double a, double b) {
    return std::abs(std::fmod(a - b + 540.0, 360.0) - 180.0);
}
double distance(const model::MetricPoint& a, const model::MetricPoint& b) {
    return std::hypot(b.x_m - a.x_m, b.y_m - a.y_m);
}

struct Road {
    std::uint32_t from{}, to{};             // junction node indexes
    std::uint32_t second{};                 // node after from
    std::vector<model::MetricPoint> points;
    std::vector<double> along;              // cumulative length per point
    std::vector<double> bearings;           // per segment
    std::vector<model::EdgeId> edges;       // per segment
    double length() const { return along.back(); }
};

struct Candidate {
    std::uint32_t road{}, segment{};
    model::MetricPoint position;
    double distance = infinity, along{};
    bool directionOk = true, clamped{};
};

// Nearest first, but within tieM the road that fits the direction wins.
void rank(std::vector<Candidate>& items) {
    const auto nearer = [](const Candidate& a, const Candidate& b) {
        return std::tie(a.distance, a.road) < std::tie(b.distance, b.road);
    };
    std::sort(items.begin(), items.end(), nearer);
    for (auto first = items.begin(); first != items.end();) {
        auto last = first + 1;
        while (last != items.end() && last->distance - first->distance <= tieM) ++last;
        std::sort(first, last, [&](const Candidate& a, const Candidate& b) {
            return a.directionOk != b.directionOk ? a.directionOk : nearer(a, b);
        });
        first = last;
    }
}

// Direction of the principal axis of fixes i..j, oriented from i to j.
double fittedBearing(const std::vector<HmmFix>& fixes, std::size_t i, std::size_t j) {
    const auto& origin = fixes[i].position;
    const double ex = fixes[j].position.x_m - origin.x_m, ey = fixes[j].position.y_m - origin.y_m;
    const double n = double(j - i + 1);
    if (n < 3) return bearing(ex, ey);
    double mx = 0, my = 0, sxx = 0, syy = 0, sxy = 0;
    for (std::size_t k = i; k <= j; ++k) {
        mx += (fixes[k].position.x_m - origin.x_m) / n;
        my += (fixes[k].position.y_m - origin.y_m) / n;
    }
    for (std::size_t k = i; k <= j; ++k) {
        const double x = fixes[k].position.x_m - origin.x_m - mx, y = fixes[k].position.y_m - origin.y_m - my;
        sxx += x * x; syy += y * y; sxy += x * y;
    }
    if (sxx + syy < 1e-12) return bearing(ex, ey);
    const double theta = 0.5 * std::atan2(2.0 * sxy, sxx - syy);
    const double dx = std::cos(theta), dy = std::sin(theta);
    return dx * ex + dy * ey < 0 ? bearing(-dx, -dy) : bearing(dx, dy);
}

// Heading per fix over at least baseline metres; later fixes keep the last one.
std::vector<std::optional<double>> headings(const std::vector<HmmFix>& fixes, double baseline) {
    std::vector<std::optional<double>> out(fixes.size());
    std::size_t j = 0;
    for (std::size_t i = 0; i < fixes.size(); ++i) {
        j = std::max(j, i + 1);
        while (j < fixes.size() && distance(fixes[i].position, fixes[j].position) < baseline) ++j;
        if (j >= fixes.size()) break;
        out[i] = fittedBearing(fixes, i, j);
    }
    for (std::size_t i = 1; i < out.size(); ++i)
        if (!out[i]) out[i] = out[i - 1];
    return out;
}

std::optional<double> speedAt(const std::vector<HmmFix>& fixes, std::size_t i) {
    if (fixes.size() < 2) return {};
    const auto& b = fixes[i ? i : 1];
    const auto& a = fixes[i ? i - 1 : 0];
    if (!a.timestampMs || !b.timestampMs || *b.timestampMs <= *a.timestampMs) return {};
    return distance(a.position, b.position) * 1000.0 / double(*b.timestampMs - *a.timestampMs);
}
} // namespace

struct HmmModel::Impl {
    std::vector<Road> roads;
    std::vector<model::MetricPoint> nodes;
    std::vector<std::vector<std::pair<std::uint32_t, double>>> next;  // junction -> (junction, metres)
    std::unordered_map<std::uint64_t, std::uint32_t> roadOf;          // node pair of a segment -> road
    std::vector<std::vector<std::uint32_t>> before;                   // node -> nodes with an edge to it
    std::multimap<std::pair<double, double>, std::uint32_t> nodeAt;   // exact position -> node
    bgi::rtree<Value, bgi::rstar<16>> index;

    static std::uint64_t key(std::uint32_t a, std::uint32_t b) { return std::uint64_t(a) << 32 | b; }

    bool plannedOpposite(const RoutePrior& prior, std::uint32_t id) const {
        const auto back = roadOf.find(key(roads[id].second, roads[id].from));
        return back != roadOf.end() && prior.count(back->second);
    }

    std::vector<Candidate> candidates(const HmmFix& fix, double radius, std::optional<double> heading,
                                      std::size_t limit) const {
        const double x = fix.position.x_m, y = fix.position.y_m;
        std::unordered_map<std::uint32_t, Candidate> nearest;
        const Box area(Point(x - radius, y - radius), Point(x + radius, y + radius));
        for (auto it = index.qbegin(bgi::intersects(area)); it != index.qend(); ++it) {
            const auto [id, segment] = it->second;
            const auto& road = roads[id];
            const auto& a = road.points[segment];
            const auto& b = road.points[segment + 1];
            const double dx = b.x_m - a.x_m, dy = b.y_m - a.y_m, length = road.along[segment + 1] - road.along[segment];
            const double t = length > 0 ? std::clamp(((x - a.x_m) * dx + (y - a.y_m) * dy) / (dx * dx + dy * dy), 0.0, 1.0) : 0.0;
            const model::MetricPoint hit{a.x_m + t * dx, a.y_m + t * dy};
            const double d = distance(fix.position, hit), along = road.along[segment] + t * length;
            if (d > radius + 1e-6) continue;
            auto& best = nearest[id];
            if (d < best.distance || (d == best.distance && along < best.along))
                best = {id, segment, hit, d, along, true, false};
        }
        std::vector<Candidate> found;
        found.reserve(nearest.size());
        for (auto& [id, c] : nearest) {
            const auto& road = roads[id];
            const auto after = std::upper_bound(road.along.begin(), road.along.end(), c.along) - road.along.begin();
            c.segment = std::uint32_t(std::clamp<std::ptrdiff_t>(after - 1, 0, std::ptrdiff_t(road.edges.size()) - 1));
            c.clamped = c.along <= clampEpsilonM || c.along >= road.length() - clampEpsilonM;
            if (heading) c.directionOk = angleBetween(*heading, road.bearings[c.segment]) <= headingToleranceDeg;
            found.push_back(c);
        }
        rank(found);
        // At most one road per direction between the same two junctions.
        std::vector<Candidate> kept;
        for (const auto& c : found) {
            const auto& r = roads[c.road];
            const bool taken = std::any_of(kept.begin(), kept.end(), [&](const Candidate& k) {
                return (roads[k.road].from == r.from && roads[k.road].to == r.to);
            });
            if (!taken) kept.push_back(c);
        }
        rank(kept);
        if (kept.size() > limit) kept.resize(limit);
        return kept;
    }

    // Junctions within limit metres of start.
    void reach(std::uint32_t start, double limit, std::unordered_map<std::uint32_t, double>& out) const {
        using Item = std::pair<double, std::uint32_t>;
        std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
        out.clear();
        out[start] = 0;
        queue.push({0, start});
        while (!queue.empty()) {
            const auto [d, node] = queue.top();
            queue.pop();
            if (d > out[node]) continue;
            for (const auto& [to, metres] : next[node]) {
                const double total = d + metres;
                if (total > limit) continue;
                const auto [it, added] = out.emplace(to, total);
                if (!added && total >= it->second) continue;
                it->second = total;
                queue.push({total, to});
            }
        }
    }
};

HmmModel::HmmModel(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
HmmModel::~HmmModel() = default;
std::size_t HmmModel::roadCount() const { return impl_->roads.size(); }

std::shared_ptr<const HmmModel> HmmModel::build(const model::GraphData& graph,
                                                const std::shared_ptr<std::atomic_bool>& cancel) {
    const auto stopped = [&] { return cancel && cancel->load(); };
    auto impl = std::make_unique<Impl>();
    auto& m = *impl;
    std::unordered_map<std::uint64_t, std::uint32_t> indexOf;
    indexOf.reserve(graph.nodes.size());
    for (const auto& node : graph.nodes) {
        indexOf.emplace(node.id.value, std::uint32_t(m.nodes.size()));
        m.nodeAt.emplace(std::pair{node.position.x_m, node.position.y_m}, std::uint32_t(m.nodes.size()));
        m.nodes.push_back(node.position);
    }
    std::vector<std::vector<std::uint32_t>> after(m.nodes.size());
    m.before.resize(m.nodes.size());
    std::unordered_map<std::uint64_t, model::EdgeId> edgeOf;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> order;  // first edge per node pair, input order
    edgeOf.reserve(graph.edges.size());
    for (const auto& edge : graph.edges) {
        const auto a = indexOf.find(edge.from.value), b = indexOf.find(edge.to.value);
        if (edge.geometry.size() != 2 || a == indexOf.end() || b == indexOf.end())
            throw std::invalid_argument("map matching needs two-point edges between known nodes");
        if (a->second == b->second || !edgeOf.emplace(Impl::key(a->second, b->second), edge.id).second) continue;
        order.emplace_back(a->second, b->second);
        after[a->second].push_back(b->second);
        m.before[b->second].push_back(a->second);
    }
    if (stopped()) return {};
    // A shape point: exactly two neighbours, and traffic passes straight through.
    std::vector<char> shape(m.nodes.size());
    const auto has = [](const std::vector<std::uint32_t>& list, std::uint32_t node) {
        return std::find(list.begin(), list.end(), node) != list.end();
    };
    for (std::uint32_t v = 0; v < m.nodes.size(); ++v) {
        std::vector<std::uint32_t> around = after[v];
        for (auto n : m.before[v]) if (!has(around, n)) around.push_back(n);
        shape[v] = around.size() == 2 &&
            has(m.before[v], around[0]) == has(after[v], around[1]) &&
            has(m.before[v], around[1]) == has(after[v], around[0]);
    }
    const auto walk = [&](std::uint32_t a, std::uint32_t b) {
        const auto id = std::uint32_t(m.roads.size());
        Road road;
        road.from = a;
        road.second = b;
        road.points = {m.nodes[a]};
        road.along = {0.0};
        for (;;) {
            m.roadOf.emplace(Impl::key(a, b), id);
            const double dx = m.nodes[b].x_m - m.nodes[a].x_m, dy = m.nodes[b].y_m - m.nodes[a].y_m;
            road.points.push_back(m.nodes[b]);
            road.along.push_back(road.along.back() + std::hypot(dx, dy));
            road.bearings.push_back(bearing(dx, dy));
            road.edges.push_back(edgeOf.at(Impl::key(a, b)));
            if (!shape[b]) break;
            const auto n = std::find_if(after[b].begin(), after[b].end(), [a = a](auto c) { return c != a; });
            if (n == after[b].end() || m.roadOf.count(Impl::key(b, *n))) break;
            a = std::exchange(b, *n);
        }
        road.to = b;
        m.roads.push_back(std::move(road));
    };
    for (const auto& [a, b] : order)
        if (!shape[a] && !m.roadOf.count(Impl::key(a, b))) walk(a, b);
    for (const auto& [a, b] : order)  // closed rings without a junction
        if (!m.roadOf.count(Impl::key(a, b))) walk(a, b);
    if (stopped()) return {};
    m.next.resize(m.nodes.size());
    std::vector<Value> segments;
    segments.reserve(order.size());
    for (std::uint32_t id = 0; id < m.roads.size(); ++id) {
        const auto& road = m.roads[id];
        m.next[road.from].emplace_back(road.to, road.length());
        for (std::uint32_t s = 0; s + 1 < road.points.size(); ++s) {
            const auto& a = road.points[s];
            const auto& b = road.points[s + 1];
            segments.push_back({Box(Point(std::min(a.x_m, b.x_m), std::min(a.y_m, b.y_m)),
                                    Point(std::max(a.x_m, b.x_m), std::max(a.y_m, b.y_m))), {id, s}});
        }
    }
    m.index = decltype(m.index)(segments);
    if (stopped()) return {};
    return std::shared_ptr<const HmmModel>(new HmmModel(std::move(impl)));
}

RoutePrior HmmModel::routePrior(const std::vector<model::MetricPoint>& route) const {
    const auto& m = *impl_;
    RoutePrior prior;
    const auto add = [&](std::uint32_t a, std::uint32_t b) {
        const auto road = m.roadOf.find(Impl::key(a, b));
        if (road != m.roadOf.end()) prior.emplace(road->second, prior.size());
        return road != m.roadOf.end();
    };
    for (std::size_t i = 1; i < route.size(); ++i) {
        const auto [b, bEnd] = m.nodeAt.equal_range({route[i].x_m, route[i].y_m});
        const auto [a, aEnd] = m.nodeAt.equal_range({route[i - 1].x_m, route[i - 1].y_m});
        bool found = false;
        for (auto to = b; to != bEnd && !found; ++to)
            for (auto from = a; from != aEnd && !found; ++from) found = add(from->second, to->second);
        if (found || i != 1 || a != aEnd) continue;
        // A rerouted route starts inside its first edge.
        for (auto to = b; to != bEnd && !found; ++to)
            for (const auto from : m.before[to->second]) {
                const auto& p = m.nodes[from];
                if (distance(p, route[0]) + distance(route[0], route[1]) - distance(p, route[1]) > 0.001) continue;
                found = add(from, to->second);
                if (found) break;
            }
    }
    return prior;
}

std::vector<HmmPoint> HmmModel::match(const std::vector<HmmFix>& fixes, const HmmParameters& p,
                                      const RoutePrior* prior, const std::atomic_bool* cancel) const {
    const auto& m = *impl_;
    const auto stopped = [&] { return cancel && cancel->load(); };
    struct Step {
        std::size_t fix{};
        std::vector<Candidate> candidates;
        std::vector<double> score;           // best log probability ending here
        std::vector<std::size_t> previous;   // its candidate in the step before
    };
    std::vector<Step> steps;
    const auto heading = headings(fixes, p.headingBaselineM);
    std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, double>> reachable;
    for (std::size_t i = 0; i < fixes.size(); ++i) {
        if (stopped()) return {};
        const auto& fix = fixes[i];
        if (!std::isfinite(fix.position.x_m) || !std::isfinite(fix.position.y_m)) continue;
        const double sigma = std::max(fix.sigmaM, p.sigmaMinM);
        const auto speed = speedAt(fixes, i);
        const bool moving = heading[i] && (!speed || *speed >= p.minHeadingSpeedMps);
        Step step;
        step.fix = i;
        step.candidates = m.candidates(fix, std::max(p.radiusM, 3.0 * sigma),
                                       moving ? heading[i] : std::nullopt, p.maxCandidates);
        if (step.candidates.empty()) continue;
        const auto& now = step.candidates;
        for (const auto& c : now) {
            const double z = c.distance / sigma;
            double score = -0.5 * z * z - std::log(sigma) - halfLog2Pi;
            if (c.clamped) score -= p.clampedWeight;
            // The plan names a road, not a direction: a vehicle that turned round on it
            // gets the bonus on the opposite side (the original kept it on the planned
            // side, which outweighed the direction penalty until the window emptied).
            if (prior && c.directionOk && (prior->count(c.road) || (moving && m.plannedOpposite(*prior, c.road))))
                score += p.priorWeight;
            step.score.push_back(score);
        }
        step.previous.assign(now.size(), 0);
        if (!steps.empty()) {
            const auto& last = steps.back();
            const double straight = distance(fixes[last.fix].position, fix.position);
            const double limit = p.maxRouteM + p.routeSlack * straight;
            // One bounded search per junction the vehicle could leave by.
            std::unordered_map<std::uint32_t, double> budget;
            for (const auto& a : last.candidates) {
                const double rest = limit - std::max(0.0, m.roads[a.road].length() - a.along);
                if (rest < 0) continue;
                const auto [it, added] = budget.emplace(m.roads[a.road].to, rest);
                if (!added) it->second = std::max(it->second, rest);
            }
            reachable.clear();
            for (const auto& [node, metres] : budget) m.reach(node, metres, reachable[node]);
            const auto transition = [&](const Candidate& a, const Candidate& b) {
                const auto& from = m.roads[a.road];
                const auto& to = m.roads[b.road];
                double route = std::abs(b.along - a.along);
                if (a.road != b.road) {
                    const double rest = std::max(0.0, from.length() - a.along);
                    if (rest > limit) return p.unreachableLog;
                    const auto& nodes = reachable[from.to];
                    const auto hit = nodes.find(to.from);
                    if (hit == nodes.end() || hit->second > limit - rest) return p.unreachableLog;
                    route = rest + hit->second + b.along;
                }
                double log = -std::log(p.betaM) - std::abs(route - straight) / p.betaM
                    - p.turnWeight * angleBetween(to.bearings.front(), from.bearings.back()) / 180.0;
                if (!b.directionOk) log -= p.directionWeight;
                if (prior) {
                    const auto was = prior->find(a.road), is = prior->find(b.road);
                    if (was != prior->end() && is != prior->end() && is->second < was->second) log -= p.priorOrderWeight;
                }
                return log;
            };
            for (std::size_t k = 0; k < now.size(); ++k) {
                double best = logFloor;
                for (std::size_t j = 0; j < last.candidates.size(); ++j) {
                    const double value = last.score[j] + transition(last.candidates[j], now[k]);
                    if (value > best) { best = value; step.previous[k] = j; }
                }
                step.score[k] = std::max(best + step.score[k], logFloor);
            }
        }
        steps.push_back(std::move(step));
    }
    std::vector<HmmPoint> out(steps.size());
    if (steps.empty()) return out;
    const auto& scores = steps.back().score;
    std::size_t pick = std::size_t(std::max_element(scores.begin(), scores.end()) - scores.begin());
    for (std::size_t t = steps.size(); t-- > 0;) {
        const auto& c = steps[t].candidates[pick];
        out[t] = {steps[t].fix, m.roads[c.road].edges[c.segment], c.position, c.distance};
        pick = steps[t].previous[pick];
    }
    return out;
}

} // namespace p1::algorithms::g5
