// Road network model contract (DEC-20261126-1-road-model-01, scheme A).
#include "TestSupport.h"
#include "core/BoostAStar.h"
#include "roadmodel/RoadModel.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <algorithm>
#include <atomic>
#include <string>
#include <thread>

using namespace p1::algorithms;
using namespace p1::algorithms::roadmodel;
using test_support::require;

namespace {
constexpr GeoPoint kWuhan{30.55, 114.32};

Input base() {
    Input in;
    in.metadata = {"test", "v1", "unit", {}};
    in.origin = kWuhan;
    return in;
}
// rows x cols grid, ~step_m apart, two-way, every edge usable by cars.
Input grid(int rows, int cols, double step_m) {
    auto in = base();
    const double dLat = step_m / 111195.0, dLon = dLat / std::cos(kWuhan.lat_deg * M_PI / 180);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c)
            in.nodes.push_back({kWuhan.lat_deg + (r - rows / 2) * dLat, kWuhan.lon_deg + (c - cols / 2) * dLon});
    std::uint64_t id = 1;
    auto link = [&](std::uint32_t a, std::uint32_t b) {
        in.edges.push_back({model::EdgeId(id++), a, b, true});
        in.edges.push_back({model::EdgeId(id++), b, a, true});
    };
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < cols; ++c) {
            const auto i = std::uint32_t(r * cols + c);
            if (c + 1 < cols) link(i, i + 1);
            if (r + 1 < rows) link(i, i + std::uint32_t(cols));
        }
    return in;
}
// Reference for turn rules: Bellman-Ford over (arrival edge) states.
double exhaustive(const RoadModel& m, const Input& in, std::uint32_t from, std::uint32_t to, bool noUTurn, bool open) {
    const auto& edges = m.graph().edges;
    const double inf = std::numeric_limits<double>::infinity();
    if (from == to) return 0;
    std::vector<double> best(edges.size(), inf);
    auto closed = [&](std::uint64_t node) {
        return !open && std::find(in.blocked_nodes.begin(), in.blocked_nodes.end(), std::uint32_t(node - 1)) != in.blocked_nodes.end();
    };
    auto banned = [&](model::EdgeId a, model::EdgeId b) {
        return std::any_of(in.bans.begin(), in.bans.end(), [&](const TurnBan& x) { return x.from == a && x.to == b; });
    };
    for (std::size_t i = 0; i < edges.size(); ++i)
        if (edges[i].from.value == from + 1) best[i] = edges[i].length_m;
    for (bool changed = true; changed;) {
        changed = false;
        for (std::size_t a = 0; a < edges.size(); ++a) {
            if (best[a] == inf || closed(edges[a].to.value)) continue;
            const auto legal = [&](std::size_t b) { return edges[b].from == edges[a].to && !banned(edges[a].id, edges[b].id); };
            bool onward = false; // any legal exit that is not a reversal
            for (std::size_t b = 0; b < edges.size(); ++b) onward |= legal(b) && edges[b].to != edges[a].from;
            for (std::size_t b = 0; b < edges.size(); ++b)
                if (legal(b) && !(noUTurn && onward && edges[b].to == edges[a].from) && best[a] + edges[b].length_m < best[b] - 1e-9) {
                    best[b] = best[a] + edges[b].length_m;
                    changed = true;
                }
        }
    }
    double result = inf;
    for (std::size_t i = 0; i < edges.size(); ++i)
        if (edges[i].to.value == to + 1) result = std::min(result, best[i]);
    return result;
}
} // namespace

int main() {
    test_support::Runner test;
    {
        const std::string tag;

        test(tag + "projection round trip and surface distance", [&] {
            auto in = grid(2, 2, 100);
            const auto m = build(in);
            std::mt19937 rng(7);
            std::uniform_real_distribution<double> off(-0.45, 0.45);
            for (int i = 0; i < 200; ++i) {
                const GeoPoint g{kWuhan.lat_deg + off(rng), kWuhan.lon_deg + off(rng)};
                const auto back = m->unproject(m->project(g));
                require(m->distance_m(g, back) < 1e-6, "round trip error >= 1e-6 m within 50 km");
            }
            const auto o = m->project(kWuhan);
            require(std::hypot(o.x_m, o.y_m) < 1e-6, "origin must map to (0,0)");
            // One degree of latitude at 30.5 N: 110.85 km on WGS84, 111.19 km on the mean sphere.
            const double d = m->distance_m({30.0, 114.32}, {31.0, 114.32});
            require(d > 110700 && d < 111300, "1 degree latitude distance out of range");
            require(!m->graph().metadata.frame.definition.empty(), "frame definition missing");
        });

        test(tag + "one-way edges and directed reachability", [&] {
            auto in = base();
            in.nodes = {{30.55, 114.32}, {30.551, 114.32}, {30.552, 114.32}};
            in.edges = {{model::EdgeId(10), 0, 1, true}, {model::EdgeId(11), 1, 2, true}};
            const auto m = build(in);
            const auto p = m->route(0, 2, Profile::General);
            require(p.status == RouteStatus::Success, "forward route missing");
            require(p.edges == std::vector<model::EdgeId>{model::EdgeId(10), model::EdgeId(11)}, "wrong edge ids");
            require(std::abs(p.total_distance_m - m->distance_m(in.nodes[0], in.nodes[2])) < 1e-3, "wrong length");
            require(m->route(2, 0, Profile::General).status == RouteStatus::Unreachable, "one-way ignored");
            require(m->route(0, 9, Profile::General).status == RouteStatus::InvalidNode, "bad index accepted");
            require(m->graph().nodes.size() == 3 && m->graph().edges.size() == 2, "export size");
        });

        test(tag + "driving profile skips non-car edges and snaps to car nodes", [&] {
            auto in = grid(3, 3, 200);
            // Make the straight middle row (3-4-5) foot-only.
            for (auto& e : in.edges)
                if ((e.from == 3 && e.to == 4) || (e.from == 4 && e.to == 5) ||
                    (e.from == 4 && e.to == 3) || (e.from == 5 && e.to == 4)) e.car = false;
            const auto m = build(in);
            const auto general = m->route(3, 5, Profile::General);
            const auto car = m->route(3, 5, Profile::Driving);
            require(general.status == RouteStatus::Success && car.status == RouteStatus::Success, "route missing");
            require(car.total_distance_m > general.total_distance_m * 1.5, "driving used a foot-only edge");
            require(m->edge_count(Profile::Driving) + 4 == m->edge_count(Profile::General), "car edge count");
            // Node 4 (centre) still has car edges up/down, so it snaps in both profiles.
            require(m->snap(in.nodes[4], Profile::Driving, true, 50) == 4u, "driving snap");
            require(!m->snap({kWuhan.lat_deg + 0.05, kWuhan.lon_deg}, Profile::General, true, 500), "snap beyond limit");
        });

        test(tag + "snap honours direction (origin needs out-edge, destination in-edge)", [&] {
            auto in = base();
            in.nodes = {{30.55, 114.32}, {30.5509, 114.32}};
            in.edges = {{model::EdgeId(1), 0, 1, true}};
            const auto m = build(in);
            require(m->snap(in.nodes[1], Profile::General, true, 500) == 0u, "origin snapped to a sink");
            require(m->snap(in.nodes[0], Profile::General, false, 500) == 1u, "destination snapped to a source");
        });

        test(tag + "A* with surface bound equals legacy exhaustive A* cost", [&] {
            auto in = grid(30, 30, 120);
            std::mt19937 rng(11);
            std::uniform_real_distribution<double> jitter(-0.0003, 0.0003);
            for (auto& n : in.nodes) { n.lat_deg += jitter(rng); n.lon_deg += jitter(rng); }
            const auto m = build(in);
            std::uniform_int_distribution<std::uint32_t> pick(0, std::uint32_t(in.nodes.size() - 1));
            for (int i = 0; i < 40; ++i) {
                const auto a = pick(rng), b = pick(rng);
                const auto fast = m->route(a, b, Profile::General);
                const auto legacy = findRoute(m->graph(), model::NodeId(a + 1), model::NodeId(b + 1));
                require(fast.status == RouteStatus::Success && legacy.status == RouteStatus::Success, "route missing");
                require(std::abs(fast.total_cost_m - legacy.total_cost_m) <= 1e-6 * (1 + legacy.total_cost_m),
                        "heuristic search is not optimal");
            }
        });

        test(tag + "cancellation", [&] {
            auto flag = std::make_shared<std::atomic_bool>(true);
            bool threw = false;
            try { build(grid(10, 10, 100), flag); } catch (const std::runtime_error&) { threw = true; }
            require(threw, "build ignored cancellation");
            const auto m = build(grid(60, 60, 100));
            const auto p = m->route(0, 3599, Profile::General, flag);
            require(p.status == RouteStatus::Cancelled && p.edges.empty(), "route ignored cancellation");
        });

        test(tag + "invalid input", [&] {
            auto in = base();
            in.nodes = {{30.55, 114.32}, {91, 114.32}};
            in.edges = {{model::EdgeId(1), 0, 1, true}};
            bool threw = false;
            try { build(in); } catch (const std::runtime_error&) { threw = true; }
            require(threw, "invalid latitude accepted");
            in.nodes[1] = in.nodes[0];
            threw = false;
            try { build(in); } catch (const std::runtime_error&) { threw = true; }
            require(threw, "graph with only zero-length edges accepted");
        });
    }
    // 3x3 grid, nodes 0..8; edge id of a->b.
    const auto edgeId = [](const Input& in, std::uint32_t a, std::uint32_t b) {
        for (const auto& e : in.edges) if (e.from == a && e.to == b) return e.id;
        throw std::runtime_error("no such edge");
    };
    test("banned turn is avoided in driving only", [&] {
        auto in = grid(3, 3, 200);
        in.nodes.push_back({in.nodes[1].lat_deg - 0.002, in.nodes[1].lon_deg}); // 9: stub below 1
        in.edges.push_back({model::EdgeId(100), 9, 1, true});
        in.bans = {{model::EdgeId(100), edgeId(in, 1, 0)}}; // no left turn 9->1->0
        const auto m = build(in);
        const auto car = m->route(9, 0, Profile::Driving);
        const auto any = m->route(9, 0, Profile::General);
        require(any.edges.size() == 2, "general mode must ignore the ban");
        require(car.status == RouteStatus::Success && car.edges.size() > 2, "ban ignored");
        for (std::size_t i = 1; i < car.edges.size(); ++i)
            require(!(car.edges[i - 1] == in.bans[0].from && car.edges[i] == in.bans[0].to), "banned pair used");
        // Same via node from another approach is still allowed.
        require(m->route(2, 0, Profile::Driving).edges.size() == 2, "ban leaked to another approach");
        for (std::size_t i = 2; i < car.nodes.size(); ++i) require(car.nodes[i] != car.nodes[i - 2], "reversed on the spot");
    });
    test("arriving edge restricts the first turn", [&] {
        auto in = grid(3, 3, 200);
        in.bans = {{edgeId(in, 3, 4), edgeId(in, 4, 5)}};
        const auto m = build(in);
        require(m->route(4, 5, Profile::Driving).edges.size() == 1, "free start");
        const auto p = m->route(4, 5, Profile::Driving, {}, edgeId(in, 3, 4));
        require(p.status == RouteStatus::Success && p.edges.size() > 1, "first turn not checked");
    });
    test("blocked node: endpoint allowed, passage only when unavoidable", [&] {
        auto in = grid(3, 3, 200);
        in.blocked_nodes = {4};
        const auto m = build(in);
        const auto round = m->route(3, 5, Profile::Driving);
        require(round.status == RouteStatus::Success && round.edges.size() == 4 && round.message.empty(), "passed the gate");
        require(m->route(3, 4, Profile::Driving).edges.size() == 1, "gate as destination");
        require(m->route(4, 3, Profile::Driving).edges.size() == 1, "gate as origin");
        require(m->route(3, 5, Profile::General).edges.size() == 2, "general mode changed");
        auto line = base();
        line.nodes = {{30.55, 114.32}, {30.551, 114.32}, {30.552, 114.32}};
        line.edges = {{model::EdgeId(1), 0, 1, true}, {model::EdgeId(2), 1, 2, true}};
        line.blocked_nodes = {1};
        const auto through = build(line)->route(0, 2, Profile::Driving);
        require(through.status == RouteStatus::Success && !through.message.empty(), "fallback missing or silent");
    });
    test("all exits banned is unreachable, cancellation works", [&] {
        auto in = base();
        in.nodes = {{30.55, 114.32}, {30.551, 114.32}, {30.552, 114.32}};
        in.edges = {{model::EdgeId(1), 0, 1, true}, {model::EdgeId(2), 1, 2, true}};
        in.bans = {{model::EdgeId(1), model::EdgeId(2)}};
        require(build(in)->route(0, 2, Profile::Driving).status == RouteStatus::Unreachable, "ban ignored");
        auto big = grid(60, 60, 100);
        big.bans = {{edgeId(big, 0, 1), edgeId(big, 1, 2)}};
        auto flag = std::make_shared<std::atomic_bool>(true);
        require(build(big)->route(0, 3599, Profile::Driving, flag).status == RouteStatus::Cancelled, "not cancelled");
        in.bans = {{model::EdgeId(2), model::EdgeId(1)}};
        bool threw = false;
        try { build(in); } catch (const std::runtime_error&) { threw = true; }
        require(threw, "non-adjacent ban accepted");
    });
    test("random rules match exhaustive search", [&] {
        std::mt19937 rng(20261222);
        int opened = 0;
        for (int round = 0; round < 12; ++round) {
            auto in = grid(5, 5, 150);
            std::uniform_real_distribution<double> jitter(-0.0004, 0.0004);
            for (auto& n : in.nodes) { n.lat_deg += jitter(rng); n.lon_deg += jitter(rng); }
            for (const auto& a : in.edges)
                for (const auto& b : in.edges)
                    if (a.to == b.from && rng() % 4 == 0) in.bans.push_back({a.id, b.id});
            if (round % 2) in.blocked_nodes = {std::uint32_t(rng() % 25)};
            const auto m = build(in);
            for (int i = 0; i < 25; ++i) {
                const std::uint32_t a = rng() % 25, b = rng() % 25;
                const auto p = m->route(a, b, Profile::Driving);
                // Preferred: no reversal on the spot; otherwise the legal optimum.
                double want = exhaustive(*m, in, a, b, true, false);
                if (!std::isfinite(want)) want = exhaustive(*m, in, a, b, false, false);
                const bool relaxed = !std::isfinite(want);
                if (relaxed) want = exhaustive(*m, in, a, b, false, true);
                if (!std::isfinite(want)) { require(p.status == RouteStatus::Unreachable, "impossible route"); continue; }
                opened += relaxed;
                require(p.status == RouteStatus::Success && p.message.empty() != relaxed && std::abs(p.total_cost_m - want) < 1e-6 * (1 + want), "not optimal");
                for (std::size_t k = 1; k < p.edges.size(); ++k)
                    require(std::none_of(in.bans.begin(), in.bans.end(), [&](const TurnBan& x) {
                        return x.from == p.edges[k - 1] && x.to == p.edges[k]; }), "banned pair used");
            }
        }
        require(opened > 0, "relaxed case not covered");
    });
    // Time based profiles: made-up speeds and lights, checked against a plain
    // search over the turn graph that knows nothing about the model.
    const auto withCosts = [](Input in, unsigned seed) {
        in.driving_costs = [seed](const model::GraphData& g) {
            EdgeCosts costs;
            for (std::size_t e = 0; e < g.edges.size(); ++e) {
                const auto mix = (g.edges[e].id.value * 2654435761u) ^ seed;
                costs.seconds.push_back(g.edges[e].length_m / double(5 + mix % 20));
                costs.enters_signal.push_back(mix / 32 % 3 == 0);
            }
            return costs;
        };
        return in;
    };
    // Least seconds + light * signals without reversing on the spot (but at dead ends).
    const auto leastTime = [](const Input& in, const RoadModel& m, std::uint32_t from, std::uint32_t to, double light) {
        const auto& edges = m.graph().edges;
        const auto costs = in.driving_costs(m.graph());
        const auto car = [&](std::size_t e) { for (const auto& x : in.edges) if (x.id == edges[e].id) return x.car; return false; };
        std::vector<double> best(edges.size(), std::numeric_limits<double>::infinity());
        const auto cost = [&](std::size_t e) { return costs.seconds[e] + light * costs.enters_signal[e]; };
        for (std::size_t e = 0; e < edges.size(); ++e) if (car(e) && edges[e].from.value == from + 1) best[e] = cost(e);
        for (bool again = true; again;) {
            again = false;
            for (std::size_t a = 0; a < edges.size(); ++a) {
                if (!std::isfinite(best[a])) continue;
                const auto v = std::uint32_t(edges[a].to.value - 1);
                if (std::find(in.blocked_nodes.begin(), in.blocked_nodes.end(), v) != in.blocked_nodes.end()) continue;
                const auto follow = [&](std::size_t b, bool back) {
                    return car(b) && edges[b].from == edges[a].to && (edges[b].to == edges[a].from) == back &&
                        std::none_of(in.bans.begin(), in.bans.end(), [&](const TurnBan& x) { return x.from == edges[a].id && x.to == edges[b].id; });
                };
                bool onward = false;
                for (int back = 0; back < 2 && !onward; ++back)
                    for (std::size_t b = 0; b < edges.size(); ++b)
                        if (follow(b, back)) { onward = true; if (best[a] + cost(b) < best[b] - 1e-12) { best[b] = best[a] + cost(b); again = true; } }
            }
        }
        double result = from == to ? 0 : std::numeric_limits<double>::infinity();
        for (std::size_t e = 0; e < edges.size(); ++e) if (edges[e].to.value == to + 1) result = std::min(result, best[e]);
        return result;
    };
    test("fastest and fewer signals are optimal within the time limit", [&] {
        std::mt19937 rng(20261224);
        int fewer = 0, limited = 0, differs = 0, tested = 0;
        for (int round = 0; round < 8; ++round) {
            auto in = withCosts(grid(5, 5, 150), rng());
            if (round % 2) for (const auto& a : in.edges) for (const auto& b : in.edges) if (a.to == b.from && rng() % 6 == 0) in.bans.push_back({a.id, b.id});
            if (round % 4 == 3) in.blocked_nodes = {std::uint32_t(rng() % 25)};
            const auto m = build(in), prepared = build(in);
            require(prepared->prepare(Algorithm::ContractionHierarchy, Profile::FewerSignals), "not prepared");
            require(prepared->prepared(Algorithm::ContractionHierarchy, Profile::Fastest), "the fastest route is needed for the limit");
            for (int i = 0; i < 30; ++i) {
                const std::uint32_t a = rng() % 25, b = rng() % 25;
                const double least = leastTime(in, *m, a, b, 0), weighted = leastTime(in, *m, a, b, kSignalSeconds);
                if (a == b || !std::isfinite(least)) continue;
                ++tested;
                const auto fast = m->route(a, b, Profile::Fastest), few = m->route(a, b, Profile::FewerSignals);
                const auto shortest = m->route(a, b, Profile::Driving);
                require(fast.status == RouteStatus::Success && std::abs(fast.travel_seconds - least) < 1e-6 * (1 + least), "not the fastest");
                require(std::abs(fast.total_cost_m - least) < 1e-6 * (1 + least), "cost is not the time");
                require(few.status == RouteStatus::Success && few.travel_seconds <= least * kFewerSignalsStretch * (1 + 1e-6), "over the time limit");
                require(few.signal_junctions <= fast.signal_junctions, "more signals than the fastest");
                const double cost = few.travel_seconds + kSignalSeconds * few.signal_junctions;
                if (std::abs(cost - weighted) > 1e-6 * (1 + weighted)) { ++limited; require(cost > weighted, "impossible cost"); }
                require(shortest.travel_seconds >= least * (1 - 1e-9) && shortest.signal_junctions >= 0, "shortest route not described");
                fewer += few.signal_junctions < fast.signal_junctions;
                differs += fast.edges != shortest.edges;
                for (const auto profile : {Profile::Fastest, Profile::FewerSignals}) {
                    const auto& want = profile == Profile::Fastest ? fast : few;
                    const auto got = prepared->route(a, b, profile, {}, {}, Algorithm::ContractionHierarchy);
                    require(got.status == want.status && std::abs(got.total_cost_m - want.total_cost_m) < 1e-6 * (1 + want.total_cost_m), "CH differs from A*");
                    require(profile != Profile::Fastest || got.algorithm == std::string("CH"), "CH was not used");
                }
            }
        }
        require(tested > 150 && fewer > 20 && limited > 5 && differs > 20, "case not covered");
    });
    test("time based profiles need driving costs", [&] {
        const auto m = build(grid(3, 3, 200));
        require(m->route(0, 8, Profile::Fastest).status == RouteStatus::Failed && !m->route(0, 8, Profile::Fastest).message.empty(), "answered without times");
        require(!m->prepare(Algorithm::ContractionHierarchy, Profile::Fastest), "prepared without times");
        const auto p = m->route(0, 8, Profile::Driving);
        require(p.status == RouteStatus::Success && p.travel_seconds < 0 && p.signal_junctions < 0, "invented a time");
        auto wrong = grid(3, 3, 200);
        wrong.driving_costs = [](const model::GraphData&) { return EdgeCosts{{1}, {0}}; };
        require(build(wrong)->route(0, 8, Profile::Fastest).status == RouteStatus::Failed, "accepted costs of another network");
    });
    // Every kernel answer must equal the A* answer of an identical model.
    for (const auto algorithm : {Algorithm::ContractionHierarchy, Algorithm::BidirectionalAStar}) {
    const std::string name = algorithmName(algorithm);
    test(name + " equals A*", [&] {
        std::mt19937 rng(20261223);
        int byKernel = 0, general = 0, relaxed = 0, unreachable = 0, turned = 0;
        for (int round = 0; round < 40; ++round) {
            auto in = grid(6, 6, 150);
            std::uniform_real_distribution<double> jitter(-0.0004, 0.0004);
            for (auto& n : in.nodes) { n.lat_deg += jitter(rng); n.lon_deg += jitter(rng); }
            for (auto& e : in.edges) e.car = rng() % 8 != 0;
            if (round % 5 == 0) // no way into nodes 0..5, so General has unreachable pairs as well
                in.edges.erase(std::remove_if(in.edges.begin(), in.edges.end(), [](const auto& e) { return e.to < 6; }), in.edges.end());
            if (round % 4) // every fourth network has no junction rules
                for (const auto& a : in.edges)
                    for (const auto& b : in.edges)
                        if (a.to == b.from && rng() % 4 == 0) in.bans.push_back({a.id, b.id});
            if (round % 4 > 1) in.blocked_nodes = {std::uint32_t(rng() % 36), std::uint32_t(rng() % 36)};
            in = withCosts(in, rng());
            const auto plain = build(in), fast = build(in);
            for (const auto profile : {Profile::Driving, Profile::General, Profile::Fastest, Profile::FewerSignals})
                require(!fast->prepared(algorithm, profile) && fast->prepare(algorithm, profile) && fast->prepared(algorithm, profile), "not prepared");
            for (int i = 0; i < 180; ++i) {
                const Profile order[] = {Profile::Driving, Profile::Driving, Profile::General, Profile::General, Profile::Fastest, Profile::FewerSignals};
                const auto profile = order[i % 6];
                const std::uint32_t a = rng() % 36, b = rng() % 36;
                std::optional<model::EdgeId> arriving;
                if (i % 2) for (const auto& e : in.edges) if (e.to == a && (!arriving || rng() % 2)) arriving = e.id;
                const auto want = plain->route(a, b, profile, {}, arriving);
                const auto got = fast->route(a, b, profile, {}, arriving, algorithm);
                require(got.status == want.status && got.message == want.message, "status or note differs");
                require(std::abs(got.total_cost_m - want.total_cost_m) < 1e-6 * (1 + want.total_cost_m), "length differs");
                require(got.nodes.size() == got.edges.size() + (got.status == RouteStatus::Success), "broken path");
                require(got.algorithm == name || std::string(got.algorithm) == "A*", "wrong algorithm name");
                (profile == Profile::General ? general : byKernel) += got.algorithm == name;
                relaxed += !want.message.empty() && want.status == RouteStatus::Success;
                unreachable += want.status == RouteStatus::Unreachable && profile == Profile::General;
                turned += arriving && want.status == RouteStatus::Success;
                require(std::string(fast->route(a, b, profile).algorithm) == "A*", "A* was not asked");
            }
        }
        require(byKernel > 1000 && general > 1000 && relaxed > 0 && unreachable > 0 && turned > 0, "case not covered");
        // Cancelled preparation leaves A* in charge.
        auto flag = std::make_shared<std::atomic_bool>(true);
        const auto m = build(grid(60, 60, 100));
        require(!m->prepare(algorithm, Profile::Driving, flag) && !m->prepared(algorithm, Profile::Driving), "preparation ignored cancellation");
        require(m->route(0, 3599, Profile::Driving, {}, {}, algorithm).status == RouteStatus::Success, "A* unavailable");
    });
    test(name + " answers several threads while others still use A*", [&] {
        auto in = grid(40, 40, 120);
        std::mt19937 rng(5);
        std::uniform_real_distribution<double> jitter(-0.0003, 0.0003);
        for (auto& n : in.nodes) { n.lat_deg += jitter(rng); n.lon_deg += jitter(rng); }
        for (const auto& a : in.edges) if (rng() % 9 == 0)
            for (const auto& b : in.edges) if (a.to == b.from && a.from != b.to) { in.bans.push_back({a.id, b.id}); break; }
        const auto m = build(in);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pairs;
        std::vector<double> want;
        for (int i = 0; i < 60; ++i) {
            pairs.push_back({rng() % 1600, rng() % 1600});
            want.push_back(m->route(pairs[i].first, pairs[i].second, Profile::Driving).total_cost_m);
        }
        std::atomic_int wrong{0}, byKernel{0};
        std::atomic_bool stop{false};
        std::vector<std::thread> readers;
        for (int t = 0; t < 4; ++t) readers.emplace_back([&] {
            for (bool last = false; !last;) {
                last = stop;
                for (std::size_t i = 0; i < pairs.size(); ++i) {
                    const auto p = m->route(pairs[i].first, pairs[i].second, Profile::Driving, {}, {}, algorithm);
                    wrong += std::abs(p.total_cost_m - want[i]) > 1e-6 * (1 + want[i]);
                    byKernel += p.algorithm == name;
                }
            }
        });
        // Dropped and prepared again while the readers go on.
        bool prepared = m->prepare(algorithm, Profile::Driving);
        prepared = m->prepare(Algorithm::AStar, Profile::Driving) && !m->prepared(algorithm, Profile::Driving) &&
                   m->prepare(algorithm, Profile::Driving) && prepared;
        stop = true;
        for (auto& r : readers) r.join();
        require(prepared && wrong == 0 && byKernel > 0, "concurrent answers differ");
    });
    }
    test("only the chosen kernel stays in memory", [&] {
        const auto m = build(grid(10, 10, 100));
        const auto ch = Algorithm::ContractionHierarchy, bi = Algorithm::BidirectionalAStar;
        require(m->prepare(ch, Profile::General) && m->prepare(ch, Profile::Driving), "CH not prepared");
        require(m->prepared(ch, Profile::General), "profiles exclude each other");
        require(m->prepare(bi, Profile::Driving) && m->prepared(bi, Profile::Driving), "bidirectional A* not prepared");
        require(!m->prepared(ch, Profile::General) && !m->prepared(ch, Profile::Driving), "CH kept");
        require(m->prepare(Algorithm::AStar, Profile::General) && !m->prepared(bi, Profile::Driving), "kernel kept with A*");
        // The landmarks need 8 mutually reachable nodes; A* serves smaller networks.
        const auto tiny = build(grid(2, 2, 100));
        require(!tiny->prepare(bi, Profile::General) && tiny->prepare(ch, Profile::General), "tiny network");
        require(tiny->route(0, 3, Profile::General, {}, {}, bi).status == RouteStatus::Success, "tiny network not routable");
    });
    return test.finish();
}
