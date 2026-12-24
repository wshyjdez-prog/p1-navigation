#include "roadmodel/detail/RouteKernel.h"

#include "external/xingdao/algorithms.hpp"

#include <limits>
#include <stdexcept>

// external/xingdao/a4_bidirectional_astar_c_api.cpp has no header of its own.
extern "C" {
void* bidirectional_astar_graph_create(
    std::int64_t node_count, std::int64_t edge_count, const std::int64_t* indptr, const std::int64_t* indices,
    const double* weights, const std::int64_t* edge_ids, const double* lon, const double* lat,
    std::int32_t* error_code, std::uint64_t* preprocess_ns, std::int64_t* landmark_count);
void bidirectional_astar_graph_destroy(void* handle);
std::int32_t bidirectional_astar_run(
    void* handle, std::int64_t start, std::int64_t goal, std::int64_t* node_buffer, std::int64_t node_capacity,
    std::int64_t* edge_buffer, std::int64_t edge_capacity, std::int64_t* node_count, std::int64_t* edge_count,
    double* total_distance, std::uint64_t* expanded_count, std::uint64_t* queue_pushes,
    std::uint64_t* scanned_edges, std::uint64_t* heuristic_evaluations, std::uint64_t* elapsed_ns,
    std::int64_t* trace_buffer, std::int64_t trace_capacity, std::int64_t* trace_count);
}

namespace p1::algorithms::roadmodel::detail {
namespace {
constexpr int kNone = -1;
constexpr std::int64_t kNoEdge = -1; // arcs that are not a road

void check(const Cancellation& c) {
    if (c && c->load(std::memory_order_relaxed)) throw std::runtime_error("已取消");
}

// The graph a kernel searches, and where road edges and nodes are in it.
struct SearchGraph {
    route_cpp17::RoadGraph graph;
    std::vector<int> ofEdge, start, goal;

    int add(const GeoPoint& g) {
        graph.coordinates.push_back({g.lon_deg, g.lat_deg});
        return static_cast<int>(graph.coordinates.size() - 1);
    }
};

std::uint32_t origin(const model::DirectedEdge& e) { return static_cast<std::uint32_t>(e.from.value - 1); }
std::uint32_t target(const model::DirectedEdge& e) { return static_cast<std::uint32_t>(e.to.value - 1); }
double costOf(const KernelInput& r, std::uint32_t e) { return r.cost ? r.cost(e) : (*r.edges)[e].length_m; }

// General: every road node and edge as it is.
SearchGraph plainGraph(const KernelInput& r, const Cancellation& c) {
    SearchGraph g;
    for (const auto& node : *r.nodes) g.start.push_back(g.add(node));
    g.goal = g.start;
    g.graph.outgoing.resize(g.graph.coordinates.size());
    for (std::uint32_t e = 0; e < r.edges->size(); ++e) {
        if (e % 4096 == 0) check(c);
        const auto& edge = (*r.edges)[e];
        g.graph.outgoing[origin(edge)].push_back({static_cast<int>(target(edge)), costOf(r, e), static_cast<std::int64_t>(e)});
    }
    return g;
}

// Cars: car edge -> graph node, plus one start and one goal node per road node.
SearchGraph turnGraph(const KernelInput& r, const Cancellation& c) {
    SearchGraph g;
    auto& graph = g.graph;
    auto &ofEdge = g.ofEdge, &start = g.start, &goal = g.goal;
    const auto& edges = *r.edges;
    const auto n = r.nodes->size();
    const auto from = [&](std::uint32_t e) { return origin(edges[e]); };
    const auto to = [&](std::uint32_t e) { return target(edges[e]); };
    const auto add = [&](std::uint32_t node) { return g.add((*r.nodes)[node]); };
    ofEdge.assign(edges.size(), kNone);
    start.assign(n, kNone);
    goal.assign(n, kNone);
    std::vector<std::uint32_t> first(n + 1, 0), out; // car edges by origin
    for (std::uint32_t e = 0; e < edges.size(); ++e)
        if (r.car(e)) ++first[from(e) + 1];
    for (std::size_t v = 0; v < n; ++v) first[v + 1] += first[v];
    out.resize(first[n]);
    auto next = first;
    for (std::uint32_t e = 0; e < edges.size(); ++e) {
        if (e % 4096 == 0) check(c);
        if (!r.car(e)) continue;
        out[next[from(e)]++] = e;
        ofEdge[e] = add(to(e));
        if (start[from(e)] == kNone) start[from(e)] = add(from(e));
        if (goal[to(e)] == kNone) goal[to(e)] = add(to(e));
    }
    graph.outgoing.resize(graph.coordinates.size());
    for (std::uint32_t e = 0; e < edges.size(); ++e) {
        if (e % 4096 == 0) check(c);
        if (ofEdge[e] == kNone) continue;
        const auto arc = [&](int source, std::uint32_t onto) {
            graph.outgoing[source].push_back({ofEdge[onto], costOf(r, onto), static_cast<std::int64_t>(onto)});
        };
        arc(start[from(e)], e);
        const auto v = to(e);
        graph.outgoing[ofEdge[e]].push_back({goal[v], 0.0, kNoEdge});
        if (r.blocked(v)) continue;
        bool onward = false;
        for (int reversal = 0; reversal < 2 && !onward; ++reversal) // reversing only at a dead end
            for (auto i = first[v]; i < first[v + 1]; ++i) {
                if ((to(out[i]) == from(e)) != (reversal == 1) || r.banned(e, out[i])) continue;
                onward = true;
                arc(ofEdge[e], out[i]);
                if (reversal) break;
            }
    }
    return g;
}

SearchGraph searchGraph(const KernelInput& r, const Cancellation& c) {
    if (r.edges->size() + 2 * r.nodes->size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) / 8)
        throw std::runtime_error("路网过大");
    return carProfile(r.profile) ? turnGraph(r, c) : plainGraph(r, c);
}

class Kernel : public RouteKernel {
public:
    Answer query(std::uint32_t from, std::uint32_t to, std::optional<std::uint32_t> arriving) const final {
        const int a = arriving ? ofEdge_.at(*arriving) : start_.at(from), b = goal_.at(to);
        Answer answer;
        if (a != kNone && b != kNone) run(a, b, answer);
        return answer;
    }

protected:
    void take(SearchGraph& g) {
        ofEdge_ = std::move(g.ofEdge);
        start_ = std::move(g.start);
        goal_ = std::move(g.goal);
    }
    virtual void run(int a, int b, Answer& answer) const = 0;

private:
    std::vector<int> ofEdge_, start_, goal_;
};

class ChKernel final : public Kernel {
public:
    ChKernel(const KernelInput& r, const Cancellation& c) {
        auto g = searchGraph(r, c);
        ch_ = route_cpp17::preprocess_ch(g.graph, [&](const route_cpp17::CHProgressEvent&) { check(c); });
        ch_.arcs.shrink_to_fit();
        take(g);
    }
    Algorithm algorithm() const noexcept override { return Algorithm::ContractionHierarchy; }

private:
    void run(int a, int b, Answer& answer) const override {
        const auto path = ch_.query(a, b);
        answer.reached = path.reachable();
        for (const auto e : path.edges)
            if (e != kNoEdge) answer.edges.push_back(static_cast<std::uint32_t>(e));
    }
    route_cpp17::ContractionHierarchy ch_;
};

class BidirectionalKernel final : public Kernel {
public:
    // The landmark bounds need start and goal inside one strongly connected
    // component. In the turn graph they never are: closing arcs, longer than
    // any route, provide that.
    static constexpr double kClosing = 1e8;
    BidirectionalKernel(const KernelInput& r, const Cancellation& c) {
        auto g = searchGraph(r, c);
        for (std::size_t v = 0; v < g.start.size(); ++v)
            if (g.start[v] != kNone && g.goal[v] != kNone && g.start[v] != g.goal[v])
                g.graph.outgoing[g.goal[v]].push_back({g.start[v], kClosing, kNoEdge});
        std::vector<std::int64_t> ptr{0}, head, id;
        std::vector<double> weight, lon, lat;
        for (std::size_t v = 0; v < g.graph.size(); ++v) {
            for (const auto& e : g.graph.outgoing[v]) {
                head.push_back(e.to);
                id.push_back(e.edge_id);
                weight.push_back(e.weight);
            }
            ptr.push_back(static_cast<std::int64_t>(head.size()));
            lon.push_back(g.graph.coordinates[v].lon);
            lat.push_back(g.graph.coordinates[v].lat);
        }
        size_ = static_cast<std::int64_t>(g.graph.size());
        take(g);
        g.graph = {};
        check(c);
        std::int32_t error = 0;
        std::uint64_t ns = 0;
        std::int64_t landmarks = 0;
        handle_.reset(bidirectional_astar_graph_create(size_, ptr.back(), ptr.data(), head.data(), weight.data(),
                                                       id.data(), lon.data(), lat.data(), &error, &ns, &landmarks));
        if (!handle_ || error) throw std::runtime_error("双向 A* 准备失败");
        check(c);
    }
    Algorithm algorithm() const noexcept override { return Algorithm::BidirectionalAStar; }

private:
    void run(int a, int b, Answer& answer) const override {
        thread_local std::vector<std::int64_t> nodes, edges;
        nodes.resize(static_cast<std::size_t>(size_));
        edges.resize(nodes.size());
        std::int64_t nodeCount = 0, edgeCount = 0, traced = 0;
        double cost = 0;
        std::uint64_t expanded, pushed, scanned, evaluated, ns;
        if (bidirectional_astar_run(handle_.get(), a, b, nodes.data(), size_, edges.data(), size_, &nodeCount,
                                    &edgeCount, &cost, &expanded, &pushed, &scanned, &evaluated, &ns, nullptr, 0,
                                    &traced))
            throw std::runtime_error("双向 A* 查询失败");
        answer.reached = cost < kClosing;
        if (!answer.reached) return;
        for (std::int64_t i = 0; i < edgeCount; ++i)
            if (edges[i] != kNoEdge) answer.edges.push_back(static_cast<std::uint32_t>(edges[i]));
    }
    struct Destroy {
        void operator()(void* handle) const { bidirectional_astar_graph_destroy(handle); }
    };
    std::unique_ptr<void, Destroy> handle_;
    std::int64_t size_{};
};
} // namespace

std::shared_ptr<const RouteKernel> prepareRouteKernel(Algorithm algorithm, const KernelInput& input,
                                                      const Cancellation& c) {
    switch (algorithm) {
    case Algorithm::ContractionHierarchy: return std::make_shared<ChKernel>(input, c);
    case Algorithm::BidirectionalAStar: return std::make_shared<BidirectionalKernel>(input, c);
    case Algorithm::AStar: break;
    }
    throw std::invalid_argument("A* 不需要准备");
}

} // namespace p1::algorithms::roadmodel::detail
