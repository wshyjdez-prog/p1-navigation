#pragma once
#include "contracts/MapGeometry.h"
#include "pal/linux/renderer/RailPainter.h"
#include "ui/common/MapColors.h"
#include <algorithm>
#include <cmath>
namespace p1::ui {
// Road classes on the map. The pyramid index stores a road's class as the
// first level it appears on (see zoom() in data/import/MapGeometry.cpp):
// 0 motorway, 5 trunk, 8 primary, 10 secondary, 11 tertiary, 12 residential,
// 15 service roads, 16 paths for walking and cycling.
constexpr int kPathClass=kRoadClasses;
inline int roadClassIndex(int firstLevel) {
    return firstLevel<=0?0:firstLevel<=5?1:firstLevel<=8?2:firstLevel<=10?3:firstLevel<=11?4:firstLevel<=12?5:firstLevel<=15?6:kPathClass;
}
// Main roads (motorway to secondary) keep their colour on every level. The others
// share one road colour on street levels, where the width shows the hierarchy;
// one level in between is mixed.
constexpr int kLastGradedLevel=14, kFirstUniformLevel=16, kMainRoadClasses=4;
inline double roadUniformity(int roadClass,int z) { return roadClass<kMainRoadClasses?0.:std::clamp(double(z-kLastGradedLevel)/(kFirstUniformLevel-kLastGradedLevel),0.,1.); }
inline QColor mixColors(QColor a,QColor b,double t) {
    auto mix=[t](int from,int to){return int(std::lround(from+(to-from)*t));};
    return {mix(a.red(),b.red()),mix(a.green(),b.green()),mix(a.blue(),b.blue())};
}
inline QColor roadFill(const MapColors& colors,int roadClass,int z) {
    return roadClass==kPathClass?colors.roadPath:mixColors(colors.roadClass[roadClass],colors.roadStreet,roadUniformity(roadClass,z));
}
// Paths have no casing: a thin light line, never mistaken for a street.
inline QColor roadEdge(const MapColors& colors,int roadClass,int z) {
    return roadClass==kPathClass?QColor(Qt::transparent):mixColors(colors.roadClassEdge[roadClass],colors.roadStreetEdge,roadUniformity(roadClass,z));
}
// Width in logical tile pixels: the real width once it is visible, a schematic
// minimum below that. metresPerPixel is the ground resolution of a tile pixel.
// Slip roads (link) are single lanes, narrower than the road they serve.
inline double roadWidthPixels(int roadClass,int z,double metresPerPixel,bool link=false) {
    static constexpr double metres[kRoadClasses+1]={14,14,12,10,8,6,4,2};
    static constexpr double schematic[kRoadClasses+1]={2.6,2.4,2.0,1.5,1.1,.7,.6,.5};
    const double scale=link?.6:1.;
    return scale*std::max(schematic[roadClass]*std::clamp(1+(z-13)*.25,.6,2.),metresPerPixel>0?metres[roadClass]/metresPerPixel:0.);
}
// Total casing (both sides). Dense low levels stay readable without one.
inline double roadCasingPixels(int z) { return z>=15?2.:z>=13?1.:0.; }

// Railway symbol for a level. Main lines appear at 10, urban lines at 12 and
// spurs and sidings at 15, yards at 16 (classifyRail() in
// data/import/FeatureRules.h). Lines in traffic always carry the railway symbol
// so that none can be taken for a road; service tracks are thin and faint.
inline renderer::RailStroke railStyle(data::MapRailKind kind,bool service,bool tunnel,int z) {
    using Style=renderer::RailStroke::Style;
    renderer::RailStroke stroke;
    const double step=std::clamp(z-12,-2,6);
    if(service) {stroke.width=.6+.08*step;stroke.style=tunnel?Style::Dashed:Style::Line;stroke.band=4;return stroke;}
    const double size=kind==data::MapRailKind::Main?1.:.8;
    stroke.style=tunnel?Style::Dashed:Style::Banded;
    stroke.width=size*(tunnel?1.2+.15*step:2.4+.3*step);
    stroke.band=tunnel?4+.5*step:size*(6+step);
    return stroke;
}
}
