// Ported G5 HMM matcher (external/g5): roads, matching, planned-route prior,
// turning round, cancellation, concurrent use.
#include "TestSupport.h"
#include "external/g5/HmmMatcher.h"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace p1::algorithms;
using test_support::require;

namespace {
struct Roads {
    model::GraphData graph;
    std::uint64_t node(double x, double y) {
        graph.nodes.push_back({model::NodeId(graph.nodes.size() + 1), {x, y}});
        return graph.nodes.size();
    }
    std::uint64_t edge(std::uint64_t a, std::uint64_t b) {
        model::DirectedEdge e;
        e.id = model::EdgeId(graph.edges.size() + 1);
        e.from = model::NodeId(a);
        e.to = model::NodeId(b);
        e.geometry = {graph.nodes[a - 1].position, graph.nodes[b - 1].position};
        e.length_m = e.cost_m = std::hypot(e.geometry[1].x_m - e.geometry[0].x_m, e.geometry[1].y_m - e.geometry[0].y_m);
        graph.edges.push_back(e);
        return e.id.value;
    }
    // Straight road along y with a point every 50 m; returns its first node.
    std::uint64_t line(double y, int count, bool twoWay) {
        const auto first = node(0, y);
        for (int i = 1; i <= count; ++i) {
            const auto n = node(50.0 * i, y);
            edge(n - 1, n);
            if (twoWay) edge(n, n - 1);
        }
        return first;
    }
};
std::vector<g5::HmmFix> drive(double x0, double step, int count, double y, double sigma = 5, int second = 0) {
    std::vector<g5::HmmFix> fixes;
    for (int i = 0; i < count; ++i) fixes.push_back({{x0 + step * i, y}, sigma, std::int64_t(second + i) * 1000 + 1});
    return fixes;
}
bool eastward(const Roads& r, model::EdgeId id) {
    const auto& g = r.graph.edges[id.value - 1].geometry;
    return g[1].x_m > g[0].x_m;
}

void roadsAndEdges() {
    Roads r;
    r.line(0, 10, true);
    const auto model = g5::HmmModel::build(r.graph);
    require(model->roadCount() == 2, "one road per direction between dead ends");
    const auto out = model->match(drive(10, 11, 12, 3));
    require(out.size() == 12, "every fix matched");
    for (const auto& p : out) {
        const auto& g = r.graph.edges[p.edge.value - 1].geometry;
        require(std::abs(p.position.y_m) < 1e-9 && std::abs(p.distanceM - 3) < 1e-9, "projected onto the road");
        require(p.position.x_m >= std::min(g[0].x_m, g[1].x_m) - 1e-9 && p.position.x_m <= std::max(g[0].x_m, g[1].x_m) + 1e-9,
                "the reported edge contains the matched point");
        require(eastward(r, p.edge), "direction of travel");
    }
    const auto back = model->match(drive(400, -11, 12, 3));
    require(!eastward(r, back.back().edge), "opposite direction of travel");
}

void ringAndInvalid() {
    Roads r;
    for (auto [x, y] : {std::pair{0., 0.}, {100., 0.}, {100., 100.}, {0., 100.}}) r.node(x, y);
    for (int i = 1; i <= 4; ++i) r.edge(i, i % 4 + 1);
    const auto model = g5::HmmModel::build(r.graph);
    require(model->roadCount() == 1, "a closed ring is one road");
    require(model->match(drive(10, 10, 5, 1)).size() == 5, "ring matched");
    r.graph.edges[0].geometry.push_back({5, 5});
    bool thrown = false;
    try { g5::HmmModel::build(r.graph); } catch (const std::invalid_argument&) { thrown = true; }
    require(thrown, "edges must have two points");
    require(g5::HmmModel::build({})->match(drive(0, 10, 3, 0)).empty(), "empty network");
}

void gapsAreSkipped() {
    Roads r;
    r.line(0, 20, true);
    const auto model = g5::HmmModel::build(r.graph);
    auto fixes = drive(10, 11, 9, 2);
    fixes[4].position.y_m = 5000;
    fixes[6].position.x_m = NAN;
    const auto out = model->match(fixes);
    require(out.size() == 7 && out.back().fix == 8, "fixes without a road are skipped");
    require(eastward(r, out.back().edge), "the chain continues");
}

void plannedRoute() {
    Roads r;
    r.line(0, 20, false);
    const auto b = r.line(16, 20, false);
    const auto model = g5::HmmModel::build(r.graph);
    const auto fixes = drive(10, 11, 12, 7, 10);  // 7 m from one road, 9 m from the other
    require(model->match(fixes).back().position.y_m == 0, "nearest road without a plan");
    std::vector<model::MetricPoint> route;
    for (int i = 0; i <= 20; ++i) route.push_back(r.graph.nodes[b - 1 + i].position);
    const auto prior = model->routePrior(route);
    require(prior.size() == 1, "the plan is one road");
    require(model->match(fixes, {}, &prior).back().position.y_m == 16, "the plan decides between close roads");
    route.erase(route.begin());
    route.front().x_m += 20;  // a rerouted plan starts inside an edge
    require(model->routePrior(route) == prior, "a route that starts inside an edge");
    const auto far = drive(10, 11, 12, -20, 5);
    require(model->match(far, {}, &prior).back().position.y_m == 0, "the plan does not hide leaving it");
}

void turningRound() {
    Roads r;
    const auto first = r.line(0, 20, true);
    const auto model = g5::HmmModel::build(r.graph);
    std::vector<model::MetricPoint> route;
    for (int i = 0; i <= 20; ++i) route.push_back(r.graph.nodes[first - 1 + i].position);
    const auto prior = model->routePrior(route);
    auto all = drive(300, 11, 16, 2);
    const auto back = drive(all.back().position.x_m - 11, -11, 16, 2, 5, 16);
    all.insert(all.end(), back.begin(), back.end());
    for (const auto* plan : {static_cast<const g5::RoutePrior*>(nullptr), &prior}) {
        int turned = -1;
        for (int end = 17; end <= int(all.size()); ++end) {  // 16-fix window, one fix per second
            const auto out = model->match({all.begin() + end - 16, all.begin() + end}, {}, plan);
            if (turned < 0 && !eastward(r, out.back().edge)) turned = end - 16;
            if (turned >= 0) require(!eastward(r, out.back().edge), "stays on the new direction");
        }
        require(turned > 0 && turned <= 9, "a turn on the planned road is recognised within 9 s");
    }
}

void cancelAndShare() {
    Roads r;
    for (int i = 0; i < 20; ++i) r.line(40.0 * i, 50, true);
    const auto stop = std::make_shared<std::atomic_bool>(true);
    require(!g5::HmmModel::build(r.graph, stop), "cancelled build");
    const auto model = g5::HmmModel::build(r.graph);
    require(model->match(drive(0, 11, 16, 3), {}, nullptr, stop.get()).empty(), "cancelled match");
    const auto expected = model->match(drive(0, 11, 16, 43));
    std::vector<std::thread> pool;
    std::atomic_int same{0};
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (int n = 0; n < 50; ++n) {
            const auto out = model->match(drive(0, 11, 16, 43));
            same += out.size() == expected.size() && out.back().edge == expected.back().edge;
        }
    });
    for (auto& t : pool) t.join();
    require(same == 200, "one model, several threads");
}
} // namespace

int main() {
    try {
        roadsAndEdges();
        ringAndInvalid();
        gapsAreSkipped();
        plannedRoute();
        turningRound();
        cancelAndShare();
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
    std::cout << "hmm matcher tests passed\n";
}
