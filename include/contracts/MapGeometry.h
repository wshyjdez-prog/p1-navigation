#pragma once
#include "app/ImportTypes.h"
#include "data/osmx/OsmxDataset.h"
#include <QPointF>
#include <functional>
#include <atomic>
namespace p1::data {
// link: slip road of a larger road (motorway_link and the like).
struct MapRoad { QVector<QPointF> points; QString name; int minZoom=14; bool link=false; };
// Railway tracks for display only; never part of the routing network.
// Main: railways between cities. Urban: subway, light rail, tram, monorail.
enum class MapRailKind { Main, Urban };
struct MapRail {
    QVector<QPointF> points;
    MapRailKind kind=MapRailKind::Main;
    bool service=false, bridge=false, tunnel=false; // service: sidings, yards, depots
    int minZoom=10;
};
enum class MapAreaKind { Landuse, Green, Water, Building };
struct MapArea {
    MapAreaKind kind=MapAreaKind::Landuse;
    QVector<QPointF> outer;
    QVector<QVector<QPointF>> holes;
    QString name;
    int minZoom=10;
    // Buildings: metres above the ground from the OSM tags height, building:levels,
    // min_height and building:min_level; height 0 = not tagged. part: building:part.
    float height=0, base=0;
    bool part=false;
    int osmType=0; qint64 osmId=0; // 1 = way, 2 = relation; 0 = unknown
};
struct AreaReadStats { quint64 emitted=0, skipped=0; };
// Coordinates remain WGS84 lon/lat. Invalid or incomplete polygons are omitted.
AreaReadStats visitMapAreas(const app::ImportResult&,std::shared_ptr<const OsmxDataset>,
    const std::function<void(const MapArea&)>&,const std::shared_ptr<std::atomic_bool>&);
// Streaming map geometry, independent of the routing graph and its size limits.
// Callback executes on the caller's worker. Points are WGS84 lon/lat.
void visitMapRoads(const app::ImportResult&,std::shared_ptr<const OsmxDataset>,
    const std::function<void(const MapRoad&)>&,const std::shared_ptr<std::atomic_bool>&);
// Empty for caches imported before railways were stored (import again to get them).
void visitMapRails(const app::ImportResult&,std::shared_ptr<const OsmxDataset>,
    const std::function<void(const MapRail&)>&,const std::shared_ptr<std::atomic_bool>&);
}
