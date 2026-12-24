#pragma once
// Does a matched fix count as off the planned route? (DEC-20261222-1-offroute-direction-01)
//
// Distance alone misses a vehicle that turned round and drives back along its
// route, or that uses the opposite carriageway: it stays within 15 m. The idea of
// using the direction of travel comes from the G6 navigation engine (d79dfc6,
// src/navigation/deviation.py); this is an independent C++ implementation.
//
// Off the route: more than 15 m away, or both the matched road and the GPS motion
// at least 135 degrees against the route with no part of the route nearby that runs
// the vehicle's way. The caller still requires >= 3 s and >= 3 consecutive fixes before it reroutes.
// Planar network metres. Not thread-safe: one instance per navigation session.
#include "model/Types.h"
#include "progress/RouteProgress.h"
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace p1::algorithms {

struct DepartureFix {
    model::MetricPoint position;          // GPS fix
    model::MetricPoint matched;           // reported matched point
    model::MetricPoint roadFrom, roadTo;  // directed two-point edge the fix is matched to
    std::int64_t timestampMs{};
};

struct Departure {
    bool off = false;       // evidence that the vehicle has left the route
    bool wrongWay = false;  // near the route, but driving against it
};

class RouteDeparture {
public:
    static constexpr double kDistanceM = 15.0;
    static constexpr double kWrongWayDeg = 135.0;
    static constexpr double kMotionBaselineM = 20.0;  // GPS displacement that gives a heading
    static constexpr double kMinSpeedMps = 2.0;       // slower: the heading is noise
    static constexpr std::size_t kMotionFixes = 7;

    // Null arguments: no route, assess() then reports nothing.
    void setRoute(std::shared_ptr<const RouteProgressIndex> index,
                  std::shared_ptr<const std::vector<model::MetricPoint>> geometry);
    // Forget the motion history (gap, pause, new location session).
    void reset();
    Departure assess(const DepartureFix& fix);

private:
    struct Motion { double x, y; };
    std::optional<Motion> motion() const;  // unit direction of the recent fixes
    bool routeRunsAlong(const model::MetricPoint& at, double dx, double dy) const;

    std::shared_ptr<const RouteProgressIndex> index_;
    std::shared_ptr<const std::vector<model::MetricPoint>> route_;
    std::deque<std::pair<model::MetricPoint, std::int64_t>> recent_;
};

} // namespace p1::algorithms
