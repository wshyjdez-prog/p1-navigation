#pragma once
#include "algorithms/roadmodel/RoadModel.h"
#include "data/osmx/OsmxDataset.h"
#include <functional>

namespace p1::app {
// Driving rules that belong to junctions rather than to roads:
//  - OSM type=restriction relations with one from-way, one via-node and one
//    to-way. no_* forbids that turn, only_* forbids every other exit.
//    restriction:motorcar > :motor_vehicle > :vehicle > the general tag;
//    "except" naming one of those vehicles, conditional (time-dependent) rules
//    and via-way restrictions are not applied. An ambiguous from/to pair (the
//    way passes through the via node) is skipped instead of guessed, except
//    U-turns on one way, which are all meant.
//  - Nodes a car may not pass (gates...): the most specific of motorcar,
//    motor_vehicle, vehicle, access is no/private. Other values, permit
//    included, stay open as in Navit's car profile. A barrier without an access
//    tag stays open.
// Rule scope follows the G2 road network project's importer (X02, compared in
// Comparison.md); written independently from the OSM tag definitions.
struct DrivingRules {
    std::vector<algorithms::roadmodel::TurnBan> bans; // EdgeId = OSMX edge index + 1
    std::vector<std::uint32_t> blockedNodes;          // OSMX node indices
    int appliedRelations = 0;
};
DrivingRules drivingRules(const data::OsmxDataset& roads, const std::function<bool(quint32 way)>& carWay);
}
