#pragma once
#include "algorithms/roadmodel/RoadModel.h"
#include "data/osmx/OsmxDataset.h"

namespace p1::app {
// Route modes offered on the map menu.
//  General: every routable way (current behaviour; footways, steps... included).
//  Driving: only ways a car may use, following Navit 0.5.7's "car" vehicle
//           profile (navit.xml roadprofile item types) and its OSM mapping in
//           maptool/osm.c. Pedestrian streets, footways, paths, cycleways,
//           steps, bridleways, construction and unmapped types are excluded;
//           motorcar / motor_vehicle / vehicle = no|private|agricultural|
//           forestry|delivery|destination remove car access (a more specific
//           "yes" overrides a general access=no, as in Navit).
//           Shortest distance.
//  Fastest, FewerSignals: the same roads and rules as Driving, by estimated
//           time, or time plus 30 s per signalled junction but at most 1.25
//           times the fastest route (DEC-20261224-1-route-options-01, A).
enum class RouteMode { General, Driving, Fastest, FewerSignals };
inline constexpr RouteMode kRouteModes[] = {RouteMode::General, RouteMode::Driving, RouteMode::Fastest, RouteMode::FewerSignals};
constexpr bool isDriving(RouteMode mode) { return mode != RouteMode::General; }
algorithms::roadmodel::Profile routeProfile(RouteMode mode);
QString routeModeName(RouteMode mode);
QString routeModeTitle(RouteMode mode);                       // of a route planned in this mode: “时间最短”, “一般路线”
// "general" / "driving" / "fastest" / "fewerSignals": preference, history and server API.
QString routeModeKey(RouteMode mode);
RouteMode routeModeFromKey(const QString& key);               // unknown or empty: General
// Route algorithms offered on the map menu; same routes, different speed and
// memory (DEC-20261222-1-route-selector-01). Keys are stored as preference.
using RouteAlgorithm = algorithms::roadmodel::Algorithm;
QString routeAlgorithmName(RouteAlgorithm algorithm);
QString routeAlgorithmKey(RouteAlgorithm algorithm);          // "ch" / "bidirectional" / "astar"
RouteAlgorithm routeAlgorithmFromKey(const QString& key);     // unknown or empty: CH
// True when a car may use the way under the Navit-derived rules above.
bool carAllowed(const data::OsmxDataset& roads, quint32 wayIndex);
}
