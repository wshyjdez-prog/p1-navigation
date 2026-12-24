// Off-route evidence (progress/RouteDeparture.h): distance, driving against the
// route, matching errors, standing still, roads the route uses in both directions.
#include "TestSupport.h"
#include "progress/RouteDeparture.h"
#include <iostream>
#include <stdexcept>

using namespace p1::algorithms;
using model::MetricPoint;
using test_support::require;

namespace {
using Line = std::vector<MetricPoint>;

RouteDeparture onRoute(const Line& line) {
    RouteDeparture d;
    d.setRoute(buildRouteProgressIndex(line), std::make_shared<const Line>(line));
    return d;
}

// GPS from (x, y) by `step` metres per second along x; the matched road runs along `road` (+1 east, -1 west).
struct Run { int off = 0, wrong = 0, firstWrong = -1; };
Run drive(RouteDeparture& d, double x, double y, double step, int road, int count, std::int64_t second = 0) {
    Run r;
    for (int i = 0; i < count; ++i, x += step) {
        const auto e = d.assess({{x, y}, {x, y}, {x - 50.0 * road, y}, {x + 50.0 * road, y}, (second + i) * 1000 + 1});
        r.off += e.off;
        r.wrong += e.wrongWay;
        if (e.wrongWay && r.firstWrong < 0) r.firstWrong = i;
    }
    return r;
}
const Line east{{0, 0}, {500, 0}, {500, 0}, {1000, 0}};  // published routes repeat junction points

void alongAndAgainst() {
    auto d = onRoute(east);
    require(drive(d, 100, 3, 11, 1, 20).off == 0, "driving along the route");
    const auto back = drive(d, 309, 3, -11, -1, 10, 20);
    require(back.wrong > 0 && back.wrong == back.off, "turning round is noticed");
    require(back.firstWrong >= 1 && back.firstWrong <= 4, "after about 20 m of driving back");
    require(drive(d, 220, 3, 11, 1, 10, 30).wrong <= 3, "and clears after turning again");
}

void matchingErrorOrStanding() {
    auto d = onRoute(east);
    require(drive(d, 100, 3, 11, -1, 20).off == 0, "matched to the opposite carriageway only");
    d.reset();
    require(drive(d, 700, 3, -11, 1, 20).off == 0, "GPS alone against the route");
    d.reset();
    require(drive(d, 400, 3, 0, -1, 20).off == 0, "standing still");
    d.reset();
    require(drive(d, 400, 3, -1, -1, 20).off == 0, "too slow for a heading");
}

void distance() {
    auto d = onRoute(east);
    require(drive(d, 100, 15, 11, 1, 5).off == 0, "15 m is still on the route");
    const auto away = drive(d, 200, 15.5, 11, 1, 5, 10);
    require(away.off == 5 && away.wrong == 0, "beyond 15 m at once, whatever the direction");
    const Line north{{0, 0}, {0, 500}};
    auto crossing = onRoute(north);
    require(drive(crossing, -14, 100, 7, 1, 5).off == 0, "crossing the route");
}

void routeUsesRoadTwice() {
    // Out to a dead end and back, and both carriageways of a divided road.
    for (const double gap : {0.0, 12.0}) {
        auto d = onRoute({{0, 0}, {500, 0}, {500, gap}, {0, gap}});
        require(drive(d, 100, 0, 11, 1, 20).off == 0, "outbound leg");
        require(drive(d, 480, gap, -11, -1, 20, 40).off == 0, "return leg");
    }
}

void historyAndRoute() {
    auto d = onRoute(east);
    drive(d, 500, 0, -11, -1, 10);
    d.reset();
    const auto again = drive(d, 390, 0, -11, -1, 6, 20);
    require(again.firstWrong >= 2, "a reset needs new motion first");
    d.setRoute(nullptr, nullptr);
    require(drive(d, 300, 100, -11, -1, 6, 30).off == 0, "no route, no evidence");
}
} // namespace

int main() try {
    alongAndAgainst();
    matchingErrorOrStanding();
    distance();
    routeUsesRoadTwice();
    historyAndRoute();
    std::cout << "departure tests passed\n";
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
