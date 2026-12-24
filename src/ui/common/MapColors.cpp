#include "ui/common/MapColors.h"

namespace p1::ui {
namespace {
MapColors lightColors() {
    MapColors c;
    c.land = "#E8EBF1"; c.road = "#FFFFFF"; c.roadEdge = "#CDD4DD"; c.majorRoad = "#FBE2A2"; c.label = "#40566D";
    c.route = "#1264DD"; c.track = "#21684F";
    c.landuse = "#E6E6EC"; c.green = "#C4E3CF"; c.water = "#A2D6EB"; c.building = "#D3DCE4"; c.buildingEdge = "#C2CDD8";
    c.waterLabel = "#1F5F86"; c.labelHalo = QColor(246, 249, 252, 226);
    c.poi = "#1160CF"; c.poiSelected = "#0C479C"; c.gps = "#D6336C"; c.position = "#1264DD";
    const char* const inside[kRoadClasses] = {"#F6CB72", "#F8D588", "#FBE2A2", "#FCEABB", "#FFFFFF", "#FFFFFF", "#F7F9FB"};
    const char* const edge[kRoadClasses] = {"#D9A544", "#DDB058", "#E3C27C", "#E2CC98", "#CDD4DD", "#D2D9E1", "#D6DCE4"};
    for (int i = 0; i < kRoadClasses; ++i) { c.roadClass[i] = inside[i]; c.roadClassEdge[i] = edge[i]; }
    c.matched = "#8E3FB0"; c.roadStreet = "#FFFFFF"; c.roadStreetEdge = "#CDD4DD"; c.roadPath = "#D5DBE3";
    c.rail = "#8795A5"; c.railGap = "#FFFFFF";
    c.routeAlt = "#0A8174"; c.routeShort = "#7A4FD0"; c.routeAny = "#A85A0A"; c.asphalt = "#5D7085"; c.haze = "#E2EFF8";
    return c;
}
MapColors darkColors() {
    MapColors c;
    c.land = "#15283A"; c.road = "#3A5066"; c.roadEdge = "#0F2030"; c.majorRoad = "#7E6A3C"; c.label = "#CBD8E4";
    c.route = "#4D9BFF"; c.track = "#90DBB8";
    c.landuse = "#1A2E41"; c.green = "#1B4039"; c.water = "#0F4562"; c.building = "#2A4056"; c.buildingEdge = "#395168";
    c.waterLabel = "#9CCBEA"; c.labelHalo = QColor(17, 33, 48, 222);
    c.poi = "#7CBBFF"; c.poiSelected = "#B5D9FF"; c.gps = "#FF8FB1"; c.position = "#4D9BFF";
    const char* const inside[kRoadClasses] = {"#A5823A", "#947640", "#7E6A3C", "#6A5F42", "#4A6178", "#3F566C", "#33485C"};
    for (int i = 0; i < kRoadClasses; ++i) { c.roadClass[i] = inside[i]; c.roadClassEdge[i] = "#0F2030"; }
    c.matched = "#D49BFF"; c.roadStreet = "#445B72"; c.roadStreetEdge = "#0F2030"; c.roadPath = "#33485C";
    c.rail = "#7F92A5"; c.railGap = "#15283A";
    c.routeAlt = "#35BBA9"; c.routeShort = "#AE95FF"; c.routeAny = "#E5A04A"; c.asphalt = "#0B1723"; c.haze = "#1C3850";
    return c;
}
}
MapColors mapColors(bool dark) { return dark ? darkColors() : lightColors(); }
}
