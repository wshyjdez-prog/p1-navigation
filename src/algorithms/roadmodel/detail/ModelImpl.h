#pragma once
// Model body (scheme A instantiates it in BoostCsrModel.cpp). It needs:
//   Geo   : explicit Geo(GeoPoint origin); MetricPoint forward(GeoPoint) const;
//           GeoPoint reverse(MetricPoint) const; double distance(GeoPoint, GeoPoint) const;
//           std::string definition() const; static constexpr const char* name;
//   Graph : a Boost.Graph directed graph with bundled EdgeProp and vertex_index,
//           built by make(node_count, endpoint pairs, properties).
// Open-source parts: Boost.Graph (graph container, filtered_graph, astar_search)
// and Boost.Geometry (R*-tree nearest-node index); the backend adds projection
// and surface distance.
#include "model/Validation.h"
#include "roadmodel/RoadModel.h"
#include "roadmodel/detail/RouteKernel.h"

#include <boost/geometry.hpp> // self-contained: cartesian strategies for the R*-tree
#include <boost/geometry/index/rtree.hpp>
#include <boost/graph/astar_search.hpp>
#include <boost/graph/filtered_graph.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <mutex>
#include <queue>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace p1::algorithms::roadmodel::detail {

struct EdgeProp {
    std::uint32_t input{}; // index into graph_.edges
    double cost{};
    bool car{};
};

inline void checkBuild(const Cancellation& c) {
    if (c && c->load(std::memory_order_relaxed)) throw std::runtime_error("已取消");
}

template <class Geo, class Graph>
class Model final : public RoadModel {
public:
    using Vertex = typename boost::graph_traits<Graph>::vertex_descriptor;
    using BPoint = boost::geometry::model::point<double, 2, boost::geometry::cs::cartesian>;
    using Value = std::pair<BPoint, std::uint32_t>;
    using Tree = boost::geometry::index::rtree<Value, boost::geometry::index::rstar<16>>;
    enum : std::uint8_t { Out = 1, In = 2, CarOut = 4, CarIn = 8, Blocked = 16 };

    template <class MakeGraph>
    Model(Input input, const Cancellation& c, MakeGraph make)
        : geo_(input.origin), nodes_(std::move(input.nodes)), makeCosts_(std::move(input.driving_costs)) {
        const auto n = nodes_.size();
        if (n == 0 || n > std::numeric_limits<std::uint32_t>::max() - 1)
            throw std::runtime_error("路网节点数无效");
        graph_.metadata = std::move(input.metadata);
        graph_.metadata.frame = {model::CoordinateSystem::LocalCartesian, model::LengthUnit::Metres,
                                 geo_.definition()};
        graph_.nodes.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            if (i % 4096 == 0) checkBuild(c);
            const auto& g = nodes_[i];
            if (!std::isfinite(g.lat_deg) || !std::isfinite(g.lon_deg) || std::abs(g.lat_deg) > 90 ||
                std::abs(g.lon_deg) > 180)
                throw std::runtime_error("路网包含非法 WGS84 坐标");
            graph_.nodes.push_back({model::NodeId(i + 1), geo_.forward(g)});
        }
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
        std::vector<EdgeProp> props;
        pairs.reserve(input.edges.size());
        props.reserve(input.edges.size());
        graph_.edges.reserve(input.edges.size());
        flags_.assign(n, 0);
        for (std::size_t i = 0; i < input.edges.size(); ++i) {
            if (i % 4096 == 0) checkBuild(c);
            const auto& e = input.edges[i];
            if (e.from >= n || e.to >= n) throw std::runtime_error("路网边引用了不存在的节点");
            if (e.from == e.to) continue;
            const double length = geo_.distance(nodes_[e.from], nodes_[e.to]);
            if (!(length > 0)) continue;
            const auto index = static_cast<std::uint32_t>(graph_.edges.size());
            graph_.edges.push_back({e.id, model::NodeId(e.from + 1), model::NodeId(e.to + 1),
                                    {graph_.nodes[e.from].position, graph_.nodes[e.to].position},
                                    length, length});
            pairs.emplace_back(e.from, e.to);
            props.push_back({index, length, e.car});
            flags_[e.from] |= Out;
            flags_[e.to] |= In;
            if (e.car) {
                flags_[e.from] |= CarOut;
                flags_[e.to] |= CarIn;
                ++carEdges_;
            }
        }
        if (graph_.edges.empty()) throw std::runtime_error("路网没有有效的非零长度边");
        checkBuild(c);
        if (!model::validateGraph(graph_).ok()) throw std::runtime_error("路网模型校验失败");
        addDrivingRules(input, props);
        graph_store_ = make(n, pairs, props);
        checkBuild(c);
        std::vector<Value> values;
        values.reserve(n);
        for (std::uint32_t i = 0; i < n; ++i)
            if (flags_[i]) {
                const auto& p = graph_.nodes[i].position;
                values.emplace_back(BPoint(p.x_m, p.y_m), i);
            }
        tree_ = Tree(values.begin(), values.end()); // packing (bulk) load
    }

    const char* backend() const noexcept override { return Geo::name; }
    model::MetricPoint project(GeoPoint g) const override { return geo_.forward(g); }
    GeoPoint unproject(model::MetricPoint m) const override { return geo_.reverse(m); }
    double distance_m(GeoPoint a, GeoPoint b) const override { return geo_.distance(a, b); }
    std::size_t edge_count(Profile p) const override {
        return carProfile(p) ? carEdges_ : graph_.edges.size();
    }

    std::optional<std::uint32_t> snap(GeoPoint geo, Profile profile, bool origin,
                                      double max_m) const override {
        if (!std::isfinite(geo.lat_deg) || !std::isfinite(geo.lon_deg)) return std::nullopt;
        const std::uint8_t need = carProfile(profile) ? (origin ? CarOut : CarIn)
                                                              : (origin ? Out : In);
        const auto p = geo_.forward(geo);
        std::vector<Value> hit;
        namespace bgi = boost::geometry::index;
        tree_.query(bgi::nearest(BPoint(p.x_m, p.y_m), 1) &&
                        bgi::satisfies([&](const Value& v) { return (flags_[v.second] & need) != 0; }),
                    std::back_inserter(hit));
        if (hit.empty() || geo_.distance(geo, nodes_[hit.front().second]) > max_m) return std::nullopt;
        return hit.front().second;
    }

    RoutePath route(std::uint32_t from, std::uint32_t to, Profile profile,
                    const Cancellation& cancellation, std::optional<model::EdgeId> arriving,
                    Algorithm algorithm) const override {
        auto best = optimal(from, to, profile, cancellation, arriving, algorithm, kSignalSeconds);
        if (profile != Profile::FewerSignals || best.status != RouteStatus::Success) return best;
        // Not at any price: a detour beyond the limit is planned again with cheaper lights.
        const auto fastest = optimal(from, to, Profile::Fastest, cancellation, arriving, algorithm, 0);
        double spent = best.elapsed_ms + fastest.elapsed_ms;
        const double limit = fastest.travel_seconds * kFewerSignalsStretch * (1 + 1e-9);
        for (double seconds = kSignalSeconds / 2; fastest.status == RouteStatus::Success && best.travel_seconds > limit; seconds /= 2) {
            best = seconds > 3 ? optimal(from, to, profile, cancellation, arriving, Algorithm::AStar, seconds) : fastest;
            if (best.status != RouteStatus::Success) break; // cancelled
            spent += seconds > 3 ? best.elapsed_ms : 0;
        }
        best.elapsed_ms = spent;
        return best;
    }

private:
    // What a route minimises: metres, or seconds plus `light` per signalled junction.
    struct Metric { const EdgeCosts* time{}; double light{}; };
    double costOf(const Metric& metric, std::uint32_t e) const {
        return metric.time ? metric.time->seconds[e] + (metric.time->enters_signal[e] ? metric.light : 0) : graph_.edges[e].length_m;
    }
    // Null without Input::driving_costs. Throws what that throws; the next call tries again.
    const EdgeCosts* costs() const {
        if (!makeCosts_) return nullptr;
        std::call_once(costsOnce_, [this] {
            auto made = makeCosts_(graph_);
            if (made.seconds.size() != graph_.edges.size() || made.enters_signal.size() != graph_.edges.size())
                throw std::runtime_error("通行时间与路网不一致");
            double least = std::numeric_limits<double>::infinity();
            for (std::size_t e = 0; e < graph_.edges.size(); ++e) {
                if (!std::isfinite(made.seconds[e]) || made.seconds[e] <= 0) throw std::runtime_error("通行时间无效");
                if (carEdge_[e]) least = std::min(least, made.seconds[e] / graph_.edges[e].length_m);
            }
            leastSecondsPerMetre_ = std::isfinite(least) ? least : 0;
            costs_ = std::move(made);
        });
        return &costs_;
    }

    RoutePath optimal(std::uint32_t from, std::uint32_t to, Profile profile, const Cancellation& cancellation,
                      std::optional<model::EdgeId> arriving, Algorithm algorithm, double light) const {
        RoutePath result;
        const auto kernel = ready(algorithm, profile);
        if (!carProfile(profile)) {
            if (kernel && viaKernel(*kernel, {}, false, from, to, {}, cancellation, result)) return result;
            return search(graph_store_, false, from, to, cancellation);
        }
        const bool timed = timeProfile(profile);
        Metric metric;
        try {
            const auto* known = costs();
            if (timed && !known) throw std::logic_error("没有通行时间数据");
            if (timed) metric = {known, profile == Profile::FewerSignals ? light : 0};
        } catch (const std::exception& e) {
            result.message = e.what(); // status is Failed
            return result;
        }
        bool strictDone = false; // the prepared kernel proved there is no preferred route
        if (kernel) {
            if (viaKernel(*kernel, metric, true, from, to, arriving, cancellation, result) &&
                result.status != RouteStatus::Unreachable) return result;
            strictDone = result.status == RouteStatus::Unreachable;
            if (strictDone && bans_.empty() && !blocked_) return result;
        }
        // Without junction rules the node-based search is already exact.
        if (bans_.empty() && !blocked_ && !timed)
            return search(boost::make_filtered_graph(graph_store_, CarOnly{&graph_store_}), true, from, to,
                          cancellation);
        // Relax one rule at a time: reversing on the spot is legal but poor,
        // passing a private gate is the last resort.
        double spent = result.elapsed_ms;
        auto attempt = [&](bool strict, bool noUTurn) {
            result = ruled(metric, from, to, arriving, strict, noUTurn, cancellation);
            result.elapsed_ms = spent += result.elapsed_ms;
            return result.status != RouteStatus::Unreachable;
        };
        if ((!strictDone && attempt(blocked_, true)) || attempt(blocked_, false) || !blocked_) return result;
        if (attempt(false, false) && result.status == RouteStatus::Success)
            result.message = "路线经过标注为禁止或私有通行的门禁节点";
        return result;
    }

public:
    bool prepare(Algorithm algorithm, Profile profile, const Cancellation& cancellation) const override {
        if (profile == Profile::FewerSignals && algorithm != Algorithm::AStar && !prepare(algorithm, Profile::Fastest, cancellation)) return false;
        for (auto& kernel : kernels_) {
            const auto old = std::atomic_load(&kernel);
            if (old && old->algorithm() != algorithm) std::atomic_store(&kernel, std::shared_ptr<const RouteKernel>{});
        }
        if (prepared(algorithm, profile)) return true;
        if (!edge_count(profile)) return false;
        try {
            KernelInput input;
            input.nodes = &nodes_;
            input.edges = &graph_.edges;
            input.profile = profile;
            if (timeProfile(profile)) {
                const Metric metric{costs(), profile == Profile::FewerSignals ? kSignalSeconds : 0};
                if (!metric.time) return false;
                input.cost = [this, metric](std::uint32_t e) { return costOf(metric, e); };
            }
            input.car = [this](std::uint32_t e) { return carEdge_[e] != 0; };
            input.blocked = [this](std::uint32_t v) { return (flags_[v] & Blocked) != 0; };
            input.banned = [this](std::uint32_t in, std::uint32_t out) { return banned(in, out); };
            std::atomic_store(&slot(profile), prepareRouteKernel(algorithm, input, cancellation));
            return true;
        } catch (const std::exception&) {
            return false; // cancelled, out of memory or rejected: A* answers as before
        }
    }
    bool prepared(Algorithm algorithm, Profile profile) const noexcept override {
        return algorithm == Algorithm::AStar || ready(algorithm, profile) != nullptr;
    }

private:
    static constexpr std::uint32_t kNone = std::numeric_limits<std::uint32_t>::max();
    using Ban = std::pair<std::uint32_t, std::uint32_t>; // indices into graph_.edges

    struct CarOnly {
        const Graph* g{};
        template <class E> bool operator()(const E& e) const { return (*g)[e].car; }
    };
    std::shared_ptr<const RouteKernel>& slot(Profile p) const { return kernels_[static_cast<std::size_t>(p)]; }
    // Null while `algorithm` is not prepared for `profile` (always for A*).
    std::shared_ptr<const RouteKernel> ready(Algorithm algorithm, Profile profile) const noexcept {
        auto kernel = std::atomic_load(&slot(profile));
        return kernel && kernel->algorithm() == algorithm ? kernel : nullptr;
    }
    struct GoalReached {};
    struct Cancelled {};

    // Fills `result` and returns true when the kernel answered (route found, none
    // exists, or cancelled); false leaves the request to A*.
    bool viaKernel(const RouteKernel& kernel, const Metric& metric, bool driving, std::uint32_t from, std::uint32_t to,
                   std::optional<model::EdgeId> arriving, const Cancellation& cancellation, RoutePath& result) const {
        const auto started = std::chrono::steady_clock::now();
        if (from >= nodes_.size() || to >= nodes_.size() || from == to) return false;
        if (cancellation && cancellation->load(std::memory_order_relaxed)) return false; // A* reports it
        try {
            std::optional<std::uint32_t> in;
            if (arriving && (blocked_ || !bans_.empty() || metric.time)) {
                const auto e = arrivingEdge(from, *arriving);
                // Leaving a closed node or a road closed to cars is not in the kernel's graph.
                if (e != kNone && (!carEdge_[e] || (flags_[from] & Blocked))) return false;
                if (e != kNone) in = e;
            }
            const auto answer = kernel.query(from, to, in);
            // The kernel is external code: never pass on a broken chain or a banned turn.
            std::uint64_t at = std::uint64_t(from) + 1;
            std::uint32_t last = in.value_or(kNone);
            for (const auto e : answer.edges) {
                if (e >= graph_.edges.size() || graph_.edges[e].from.value != at ||
                    (driving && last != kNone && banned(last, e))) return false;
                at = graph_.edges[last = e].to.value;
            }
            if (answer.reached && at != std::uint64_t(to) + 1) return false;
            result = {};
            result.dataset_id = graph_.metadata.dataset_id;
            result.data_version = graph_.metadata.version;
            result.algorithm = algorithmName(kernel.algorithm());
            if (answer.reached) {
                append(result, from, answer.edges.begin(), answer.edges.end(), driving);
                for (const auto e : answer.edges) result.total_cost_m += costOf(metric, e);
                result.status = RouteStatus::Success;
            } else {
                result.status = RouteStatus::Unreachable;
                result.message = "no directed path between the supplied nodes";
            }
            result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            return true;
        } catch (const std::exception&) {
            result = {};
            return false;
        }
    }

    template <class It>
    void append(RoutePath& result, std::uint32_t from, It first, It last, bool driving) const {
        result.nodes.push_back(model::NodeId(std::uint64_t(from) + 1));
        const auto* time = driving ? costs() : nullptr;
        if (time) { result.travel_seconds = 0; result.signal_junctions = 0; }
        for (; first != last; ++first) {
            if (time) { result.travel_seconds += time->seconds[*first]; result.signal_junctions += time->enters_signal[*first]; }
            const auto& edge = graph_.edges[*first];
            result.edges.push_back(edge.id);
            result.nodes.push_back(edge.to);
            result.total_distance_m += edge.length_m;
            result.geometry.insert(result.geometry.end(), edge.geometry.begin(), edge.geometry.end());
        }
        if (result.edges.empty()) result.geometry.push_back(graph_.nodes[from].position);
    }

    std::uint32_t arrivingEdge(std::uint32_t from, model::EdgeId id) const {
        const auto it = std::find_if(graph_.edges.begin(), graph_.edges.end(), [&](const auto& e) { return e.id == id; });
        return it != graph_.edges.end() && it->to.value == std::uint64_t(from) + 1
            ? static_cast<std::uint32_t>(it - graph_.edges.begin()) : kNone;
    }

    // Turn bans become a sorted table of (arriving edge, leaving edge) indices.
    void addDrivingRules(const Input& input, const std::vector<EdgeProp>& props) {
        for (const auto v : input.blocked_nodes) {
            if (v >= nodes_.size()) throw std::runtime_error("禁行节点不存在");
            if (flags_[v] & (CarOut | CarIn)) { flags_[v] |= Blocked; blocked_ = true; }
        }
        startsBan_.assign(graph_.edges.size(), 0);
        carEdge_.resize(props.size());
        for (std::size_t i = 0; i < props.size(); ++i) carEdge_[i] = props[i].car;
        if (input.bans.empty()) return;
        std::unordered_map<std::uint64_t, std::uint32_t> index;
        index.reserve(graph_.edges.size());
        for (std::uint32_t i = 0; i < graph_.edges.size(); ++i) index.emplace(graph_.edges[i].id.value, i);
        for (const auto& b : input.bans) {
            const auto from = index.find(b.from.value), to = index.find(b.to.value);
            if (from == index.end() || to == index.end() || !props[from->second].car || !props[to->second].car) continue;
            if (graph_.edges[from->second].to != graph_.edges[to->second].from)
                throw std::runtime_error("转向限制的两条边不相邻");
            bans_.push_back({from->second, to->second});
            startsBan_[from->second] = 1;
        }
        std::sort(bans_.begin(), bans_.end());
        bans_.erase(std::unique(bans_.begin(), bans_.end()), bans_.end());
    }

    bool banned(std::uint32_t in, std::uint32_t out) const {
        return startsBan_[in] && std::binary_search(bans_.begin(), bans_.end(), Ban{in, out});
    }

    RoutePath ruled(const Metric& metric, std::uint32_t from, std::uint32_t to, std::optional<model::EdgeId> arriving,
                    bool strict, bool noUTurn, const Cancellation& cancellation) const {
        const auto started = std::chrono::steady_clock::now();
        RoutePath result;
        result.dataset_id = graph_.metadata.dataset_id;
        result.data_version = graph_.metadata.version;
        try {
            if (from >= nodes_.size() || to >= nodes_.size()) {
                result.status = RouteStatus::InvalidNode;
                result.message = "origin or destination node index does not exist";
            } else {
                std::uint32_t in = kNone;
                if (arriving) in = arrivingEdge(from, *arriving);
                std::vector<std::uint32_t> path; // edges, destination first
                double cost = 0;
                const bool reached = from == to || edgeSearch(metric, from, to, in, strict, noUTurn, cancellation, path, cost);
                if (!reached) {
                    result.status = RouteStatus::Unreachable;
                    result.message = "no directed path between the supplied nodes";
                } else {
                    append(result, from, path.rbegin(), path.rend(), true);
                    result.total_cost_m = cost;
                    result.status = RouteStatus::Success;
                }
            }
        } catch (const Cancelled&) {
            result.status = RouteStatus::Cancelled;
            result.message = "route request cancelled";
        } catch (const std::exception& e) {
            result.status = RouteStatus::Failed;
            result.message = e.what();
        }
        result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        return result;
    }

    // A* over directed edges: the state is the edge the car arrived on, so a turn
    // ban is a lookup while relaxing (DEC-20261222-1-turn-restriction-01).
    // `noUTurn` allows reversing on the spot only at a dead end: route progress
    // cannot tell the two passes over the same road apart.
    bool edgeSearch(const Metric& metric, std::uint32_t from, std::uint32_t to, std::uint32_t in, bool strict, bool noUTurn,
                    const Cancellation& cancellation, std::vector<std::uint32_t>& path, double& cost) const {
        struct Entry { double f, g; std::uint32_t edge; bool operator<(const Entry& o) const { return f > o.f; } };
        std::vector<double> best(graph_.edges.size(), std::numeric_limits<double>::infinity());
        std::vector<double> bound(nodes_.size(), -1.0);
        std::vector<std::uint32_t> previous(graph_.edges.size(), kNone);
        std::priority_queue<Entry> queue;
        // Edge costs are the same surface metric as the bound, so it is admissible;
        // for time it is the straight line at the best speed of the network.
        const double perMetre = (metric.time ? leastSecondsPerMetre_ : 1.0) * (1.0 - 1e-9);
        auto lower = [&](std::uint32_t v) {
            if (bound[v] < 0) bound[v] = geo_.distance(nodes_[v], nodes_[to]) * perMetre;
            return bound[v];
        };
        auto expand = [&](std::uint32_t v, std::uint32_t arrived, double g, bool isStart) {
            const auto [first, last] = boost::out_edges(Vertex(v), graph_store_);
            auto relax = [&](std::uint32_t out) {
                const double next = g + costOf(metric, out);
                if (next >= best[out]) return;
                best[out] = next;
                previous[out] = isStart ? kNone : arrived;
                queue.push({next + lower(static_cast<std::uint32_t>(graph_.edges[out].to.value - 1)), next, out});
            };
            std::uint32_t reversal = kNone;
            bool onward = false;
            for (auto it = first; it != last; ++it) {
                const auto& prop = graph_store_[*it];
                if (!prop.car || (arrived != kNone && banned(arrived, prop.input))) continue;
                if (noUTurn && arrived != kNone && graph_.edges[prop.input].to == graph_.edges[arrived].from) {
                    reversal = prop.input;
                    continue;
                }
                onward = true;
                relax(prop.input);
            }
            if (!onward && reversal != kNone) relax(reversal); // dead end
        };
        expand(from, in, 0, true);
        unsigned ticks = 0;
        while (!queue.empty()) {
            const auto top = queue.top();
            queue.pop();
            if (top.g > best[top.edge]) continue; // superseded entry
            if ((++ticks & 255u) == 0 && cancellation && cancellation->load(std::memory_order_relaxed)) throw Cancelled{};
            const auto v = static_cast<std::uint32_t>(graph_.edges[top.edge].to.value - 1);
            if (v == to) {
                cost = top.g;
                for (auto e = top.edge; e != kNone; e = previous[e]) path.push_back(e);
                return true;
            }
            if (strict && (flags_[v] & Blocked)) continue;
            expand(v, top.edge, top.g, false);
        }
        return false;
    }

    template <class G>
    struct Heuristic : boost::astar_heuristic<G, double> {
        const Geo* geo;
        const std::vector<GeoPoint>* nodes;
        GeoPoint goal;
        Heuristic(const Geo* g, const std::vector<GeoPoint>* n, GeoPoint t) : geo(g), nodes(n), goal(t) {}
        // Edge costs are this same surface metric, so the straight-line bound
        // never exceeds the remaining path cost (admissible).
        double operator()(typename boost::graph_traits<G>::vertex_descriptor v) const {
            return geo->distance((*nodes)[v], goal) * (1.0 - 1e-9);
        }
    };

    template <class G>
    struct Visitor : boost::default_astar_visitor {
        typename boost::graph_traits<G>::vertex_descriptor goal;
        std::vector<std::uint32_t>* incoming;
        const Cancellation* cancellation;
        const Graph* base; // edge descriptors are shared with filtered views
        mutable unsigned ticks = 0;
        template <class V> void examine_vertex(V v, const G&) const {
            if ((++ticks & 255u) == 0 && *cancellation && (*cancellation)->load(std::memory_order_relaxed))
                throw Cancelled{};
            if (v == goal) throw GoalReached{};
        }
        template <class E> void edge_relaxed(E e, const G& g) const { (*incoming)[boost::target(e, g)] = (*base)[e].input; }
    };

    template <class G>
    RoutePath search(const G& g, bool driving, std::uint32_t from, std::uint32_t to, const Cancellation& cancellation) const {
        const auto started = std::chrono::steady_clock::now();
        RoutePath result;
        result.dataset_id = graph_.metadata.dataset_id;
        result.data_version = graph_.metadata.version;
        const auto n = nodes_.size();
        try {
            if (from >= n || to >= n) {
                result.status = RouteStatus::InvalidNode;
                result.message = "origin or destination node index does not exist";
            } else {
                std::vector<double> distance(n, std::numeric_limits<double>::infinity());
                std::vector<double> rank(n, std::numeric_limits<double>::infinity());
                std::vector<boost::default_color_type> color(n, boost::white_color);
                std::vector<std::uint32_t> incoming(n, std::numeric_limits<std::uint32_t>::max());
                const auto index = boost::get(boost::vertex_index, graph_store_);
                bool reached = from == to;
                if (!reached) {
                    try {
                        boost::astar_search(g, Vertex(from), Heuristic<G>(&geo_, &nodes_, nodes_[to]),
                            boost::weight_map(boost::get(&EdgeProp::cost, graph_store_))
                                .distance_map(boost::make_iterator_property_map(distance.begin(), index))
                                .rank_map(boost::make_iterator_property_map(rank.begin(), index))
                                .color_map(boost::make_iterator_property_map(color.begin(), index))
                                .distance_inf(std::numeric_limits<double>::infinity())
                                .visitor(Visitor<G>{{}, Vertex(to), &incoming, &cancellation, &graph_store_}));
                    } catch (const GoalReached&) { reached = true; }
                }
                if (!reached) {
                    result.status = RouteStatus::Unreachable;
                    result.message = "no directed path between the supplied nodes";
                } else {
                    std::vector<std::uint32_t> path;
                    for (std::uint32_t v = to; v != from;) {
                        const auto e = incoming[v];
                        if (e == std::numeric_limits<std::uint32_t>::max() || path.size() >= n)
                            throw std::logic_error("broken predecessor edge chain");
                        path.push_back(e);
                        v = static_cast<std::uint32_t>(graph_.edges[e].from.value - 1);
                    }
                    append(result, from, path.rbegin(), path.rend(), driving);
                    result.total_cost_m = from == to ? 0.0 : distance[to];
                    result.status = RouteStatus::Success;
                }
            }
        } catch (const Cancelled&) {
            result.status = RouteStatus::Cancelled;
            result.message = "route request cancelled";
        } catch (const std::exception& e) {
            result.status = RouteStatus::Failed;
            result.message = e.what();
        }
        if (result.status != RouteStatus::Success) {
            result.nodes.clear(); result.edges.clear(); result.geometry.clear();
            result.total_cost_m = 0; result.total_distance_m = 0;
        }
        result.elapsed_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - started).count();
        return result;
    }

    Geo geo_;
    std::vector<GeoPoint> nodes_;
    std::vector<std::uint8_t> flags_;
    std::size_t carEdges_ = 0;
    Graph graph_store_;
    Tree tree_;
    bool blocked_ = false;                // any Blocked node
    std::vector<Ban> bans_;               // sorted
    std::vector<std::uint8_t> startsBan_; // per edge
    std::vector<std::uint8_t> carEdge_;   // per edge
    std::function<EdgeCosts(const model::GraphData&)> makeCosts_;
    mutable std::once_flag costsOnce_;
    mutable EdgeCosts costs_;             // valid once costs() has returned
    mutable double leastSecondsPerMetre_ = 0;
    mutable std::array<std::shared_ptr<const RouteKernel>, kProfiles> kernels_; // by profile; atomic access only, empty until prepared
};

} // namespace p1::algorithms::roadmodel::detail
