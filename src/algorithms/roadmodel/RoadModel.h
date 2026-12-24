#pragma once
// Road network model (DEC-20261126-1-road-model-01, scheme A). Built once per
// loaded network from an immutable OSMX snapshot; every query is const and may
// run on any worker concurrently. Open-source parts: Boost.Graph
// compressed_sparse_row_graph + filtered_graph + astar_search, Boost.Geometry
// R*-tree (nearest node), srs transverse Mercator and haversine (Boost 1.83).
// Node indices are OSMX node indices; the exported GraphData uses
// NodeId = index + 1 and the caller-supplied EdgeId, so FMM shapefiles and the
// legacy findRoute(GraphData) keep their ids.
#include "core/BoostAStar.h"
#include "model/Types.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace p1::algorithms::roadmodel {

struct GeoPoint {
    double lat_deg{};
    double lon_deg{};
};

struct InputEdge {
    model::EdgeId id;
    std::uint32_t from{}; // node index
    std::uint32_t to{};   // node index
    bool car{};           // usable by the car profiles (rule owned by the app)
};

// Driving must not continue from edge `from` onto edge `to` (from.to == to.from).
struct TurnBan {
    model::EdgeId from;
    model::EdgeId to;
};

// Estimated driving time per edge and whether the edge enters a signalled
// junction. Indices are those of GraphData::edges; edges closed to cars have
// values as well, without meaning.
struct EdgeCosts {
    std::vector<double> seconds;
    std::vector<std::uint8_t> enters_signal;
};

struct Input {
    model::DatasetMetadata metadata; // frame is filled in by the model
    GeoPoint origin;                 // projection origin (network centre)
    std::vector<GeoPoint> nodes;
    std::vector<InputEdge> edges;    // from != to; zero-length edges are dropped
    std::vector<TurnBan> bans;       // Driving only; bans on dropped/non-car edges are ignored
    std::vector<std::uint32_t> blocked_nodes; // Driving may start or end here, not pass through
    // Needed by the time based profiles. Called at most once, on the thread of
    // the first query or prepare() that needs it.
    std::function<EdgeCosts(const model::GraphData&)> driving_costs;
};

// Driving is the shortest route a car may take. Fastest and FewerSignals use the
// same roads and rules with another cost (DEC-20261224-1-route-options-01, A):
// estimated time, and time plus kSignalSeconds per signalled junction. A
// FewerSignals route takes at most kFewerSignalsStretch times the fastest one.
enum class Profile { General, Driving, Fastest, FewerSignals };
inline constexpr int kProfiles = 4;
constexpr bool carProfile(Profile p) { return p != Profile::General; }
constexpr bool timeProfile(Profile p) { return p == Profile::Fastest || p == Profile::FewerSignals; }
inline constexpr double kSignalSeconds = 30, kFewerSignalsStretch = 1.25;

// All three give routes of the same cost. A* works at once; the
// G4 group's kernels need prepare() first.
enum class Algorithm { AStar, BidirectionalAStar, ContractionHierarchy };
constexpr const char* algorithmName(Algorithm a) {
    return a == Algorithm::ContractionHierarchy ? "CH" : a == Algorithm::BidirectionalAStar ? "双向 A*" : "A*";
}

class RoadModel {
public:
    virtual ~RoadModel() = default;
    virtual const char* backend() const noexcept = 0;
    virtual model::MetricPoint project(GeoPoint geo) const = 0;
    virtual GeoPoint unproject(model::MetricPoint metric) const = 0;
    // Surface distance used for edge lengths and as the A* lower bound.
    virtual double distance_m(GeoPoint a, GeoPoint b) const = 0;
    // Nearest node within max_m that can start (origin) or end a route.
    virtual std::optional<std::uint32_t> snap(GeoPoint geo, Profile profile, bool origin,
                                              double max_m) const = 0;
    // Driving obeys turn bans and blocked nodes. If no route exists without
    // passing a blocked node (an endpoint behind a private gate), such nodes are
    // opened and the successful result says so in `message`. `arriving` is the
    // edge the vehicle is already on (it ends at `from`), so the first turn is
    // checked as well. `algorithm` is a wish: A* answers while it is not
    // prepared and whenever its kernel cannot (RoutePath::algorithm says which).
    virtual RoutePath route(std::uint32_t from, std::uint32_t to, Profile profile,
                            const Cancellation& cancellation = {},
                            std::optional<model::EdgeId> arriving = {},
                            Algorithm algorithm = Algorithm::AStar) const = 0;
    // Prepares a G4 kernel for one profile; route() uses it from then on. Takes
    // seconds on a city network and never blocks route(): call it on a worker,
    // one call at a time. Kernels of another algorithm are dropped, so at most
    // one per profile is in memory; AStar drops them all. FewerSignals prepares
    // Fastest as well, which its time limit is compared with. False when
    // cancelled or not possible (A* stays in use).
    virtual bool prepare(Algorithm algorithm, Profile profile, const Cancellation& cancellation = {}) const = 0;
    virtual bool prepared(Algorithm algorithm, Profile profile) const noexcept = 0; // AStar: always
    virtual std::size_t edge_count(Profile profile) const = 0;
    // Projected copy for FMM export and the legacy GraphData A*.
    const model::GraphData& graph() const noexcept { return graph_; }

protected:
    model::GraphData graph_;
};

// Throws std::runtime_error on invalid input or cancellation ("已取消").
std::shared_ptr<const RoadModel> build(Input input, const Cancellation& cancellation = {});

} // namespace p1::algorithms::roadmodel
