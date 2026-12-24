#pragma once
// Searches on the G4 group's kernels (external/xingdao): contraction hierarchy
// and bidirectional A* (DEC-20261222-1-route-kernel-01, -route-selector-01).
// They only know plain shortest paths, so for cars the junction rules are
// part of the graph they get: every car edge is a node and an arc exists only
// where the turn is legal. The road model keeps its own A* for everything these
// graphs cannot answer (see ModelImpl.h).
#include "core/BoostAStar.h"
#include "roadmodel/RoadModel.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace p1::algorithms::roadmodel::detail {

struct KernelInput {
    const std::vector<GeoPoint>* nodes{};
    const std::vector<model::DirectedEdge>* edges{}; // NodeId = node index + 1
    Profile profile{};
    std::function<double(std::uint32_t edge)> cost; // empty: length in metres
    // Car profiles only.
    std::function<bool(std::uint32_t edge)> car;
    std::function<bool(std::uint32_t node)> blocked;                 // no passage
    std::function<bool(std::uint32_t in, std::uint32_t out)> banned; // adjacent edges
};

class RouteKernel {
public:
    virtual ~RouteKernel() = default;
    virtual Algorithm algorithm() const noexcept = 0;
    struct Answer {
        bool reached{};
        std::vector<std::uint32_t> edges; // origin first
    };
    // Driving obeys every rule and reverses on the spot only at a dead end;
    // `arriving` is a car edge ending at `from`. Safe to call from several threads.
    virtual Answer query(std::uint32_t from, std::uint32_t to,
                         std::optional<std::uint32_t> arriving) const = 0;
};

// Takes seconds on a city-sized network. Throws std::runtime_error ("已取消")
// when cancelled, std::exception when the kernel rejects the graph. CH stops
// within a fraction of a second, bidirectional A* only after its preparation.
std::shared_ptr<const RouteKernel> prepareRouteKernel(Algorithm algorithm, const KernelInput& input,
                                                      const Cancellation& cancellation);

} // namespace p1::algorithms::roadmodel::detail
