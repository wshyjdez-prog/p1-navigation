#pragma once
// HMM map matching ported to C++ from the G5 group's Python implementation
// (hmm/ and mapmatch/ of g5-work3, see SOURCE.md). Newson-Krumm model with
// their direction, turn and clamped-projection terms. Differences from the
// original are listed in SOURCE.md.
//
// HmmModel is immutable once built and may be used by several threads at once.
#include "model/Types.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

namespace p1::algorithms::g5 {

struct HmmParameters {
    double sigmaMinM = 1.5;           // lower bound of a fix's sigma
    double betaM = 10.0;              // decay of |route distance - straight distance|
    double turnWeight = 0.5;          // penalty at 180 degrees between two roads
    double directionWeight = 1.0;     // road runs against the direction of travel
    double clampedWeight = 0.5;       // projection sits on a road end
    double headingBaselineM = 20.0;   // travelled distance used for the heading
    double minHeadingSpeedMps = 2.0;  // slower: heading is noise, not used
    double unreachableLog = -30.0;    // finite, so one gap cannot break the chain
    double radiusM = 50.0;            // candidate radius, at least 3 sigma
    std::size_t maxCandidates = 10;
    double maxRouteM = 150.0;         // route search limit = maxRouteM + slack * straight distance
    double routeSlack = 1.5;
    double priorWeight = 2.0;         // bonus for roads of the planned route
    double priorOrderWeight = 0.5;    // penalty for going back along it
};

struct HmmFix {
    model::MetricPoint position;               // network metres
    double sigmaM = 5.0;                       // GPS error of this fix
    std::optional<std::int64_t> timestampMs;   // for the speed gate; optional
};

struct HmmPoint {
    std::size_t fix{};             // index of the input fix
    model::EdgeId edge;            // directed edge of the input graph
    model::MetricPoint position;   // on that edge
    double distanceM{};            // fix -> position
};

// Planned route as roads of the model: road -> order of first use.
using RoutePrior = std::unordered_map<std::uint32_t, std::size_t>;

class HmmModel {
public:
    // Joins the two-point directed edges between junctions into roads and
    // indexes them. Returns null when cancelled; throws std::invalid_argument
    // for an edge without exactly two points or an unknown node.
    static std::shared_ptr<const HmmModel> build(const model::GraphData& graph,
                                                 const std::shared_ptr<std::atomic_bool>& cancel = {});
    ~HmmModel();

    // Most likely road for every fix that has a road nearby; fixes without one
    // are skipped and do not break the chain. Empty when cancelled.
    std::vector<HmmPoint> match(const std::vector<HmmFix>& fixes, const HmmParameters& parameters = {},
                                const RoutePrior* prior = nullptr,
                                const std::atomic_bool* cancel = nullptr) const;

    // Route vertices are graph nodes; only the first may lie inside an edge.
    RoutePrior routePrior(const std::vector<model::MetricPoint>& route) const;

    std::size_t roadCount() const;

private:
    struct Impl;
    explicit HmmModel(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace p1::algorithms::g5
