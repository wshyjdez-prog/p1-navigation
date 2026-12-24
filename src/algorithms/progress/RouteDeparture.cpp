#include "progress/RouteDeparture.h"
#include "progress/SegmentProjection.h"
#include <cmath>

namespace p1::algorithms {
namespace {
constexpr double kPi = 3.14159265358979323846;

double angleDeg(double ax, double ay, double bx, double by) {
    return std::abs(std::atan2(ax * by - ay * bx, ax * bx + ay * by)) * 180.0 / kPi;
}
} // namespace

void RouteDeparture::setRoute(std::shared_ptr<const RouteProgressIndex> index,
                              std::shared_ptr<const std::vector<model::MetricPoint>> geometry) {
    index_ = std::move(index);
    route_ = std::move(geometry);
    reset();
}

void RouteDeparture::reset() {
    recent_.clear();
}

std::optional<RouteDeparture::Motion> RouteDeparture::motion() const {
    if (recent_.empty()) return {};
    const auto& [now, nowMs] = recent_.back();
    for (std::size_t i = recent_.size() - 1; i-- > 0;) {
        const double dx = now.x_m - recent_[i].first.x_m, dy = now.y_m - recent_[i].first.y_m;
        const double d = std::hypot(dx, dy);
        if (d < kMotionBaselineM) continue;
        if (d < kMinSpeedMps * double(nowMs - recent_[i].second) / 1000.0) return {};
        return Motion{dx / d, dy / d};
    }
    return {};
}

// A route may use a road in both directions (dead end, planned U-turn) or both
// carriageways of a divided road: any near part that runs along (dx, dy) will do.
bool RouteDeparture::routeRunsAlong(const model::MetricPoint& at, double dx, double dy) const {
    for (std::size_t i = 1; i < route_->size(); ++i) {
        const auto& a = (*route_)[i - 1];
        const auto& b = (*route_)[i];
        if ((b.x_m - a.x_m) * dx + (b.y_m - a.y_m) * dy <= 0) continue;
        const auto hit = progress::projectOntoSegment(a.x_m, a.y_m, b.x_m, b.y_m, at.x_m, at.y_m);
        if (hit && hit->lengthM > 0 && hit->distanceM <= kDistanceM) return true;
    }
    return false;
}

Departure RouteDeparture::assess(const DepartureFix& fix) {
    recent_.emplace_back(fix.position, fix.timestampMs);
    if (recent_.size() > kMotionFixes) recent_.pop_front();
    if (!index_ || !route_) return {};
    const auto progress = measureRouteProgress(*index_, fix.matched.x_m, fix.matched.y_m);
    if (!progress) return {};
    const double rx = fix.roadTo.x_m - fix.roadFrom.x_m, ry = fix.roadTo.y_m - fix.roadFrom.y_m;
    const double road = angleDeg(rx, ry, progress->dirX, progress->dirY);

    if (progress->distanceM > kDistanceM) return {true, false};
    if (road < kWrongWayDeg) return {};
    // Both the matched road and the GPS motion must run against the route: a match
    // on the opposite carriageway alone is a matching error.
    const auto direction = motion();
    if (!direction || angleDeg(direction->x, direction->y, progress->dirX, progress->dirY) < kWrongWayDeg ||
        routeRunsAlong(fix.matched, rx, ry))
        return {};
    return {true, true};
}

} // namespace p1::algorithms
