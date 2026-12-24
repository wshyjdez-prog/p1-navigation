#pragma once
// 底图配色，与界面主题分开：服务端绘制瓦片时也使用，不能依赖 Qt Widgets。
#include <QColor>

namespace p1::ui {
constexpr int kRoadClasses=7; // motorway, trunk, primary, secondary, tertiary, residential, service
struct MapColors {
    QColor land, road, roadEdge, majorRoad, label, route, track;
    QColor landuse, green, water, building, buildingEdge;
    QColor waterLabel, labelHalo; // area names: water text, halo behind all area names
    QColor poi, poiSelected;      // POI search pins and their name labels
    QColor gps;                   // simulated GPS fixes (blurred dots, accuracy circle)
    QColor position;              // the user's own location (map.position): dot + accuracy circle
    QColor roadClass[kRoadClasses];     // road interiors by class, an even grey scale
    QColor roadClassEdge[kRoadClasses]; // matching casings
    QColor matched;               // map-matched path; apart from every road class
    QColor roadStreet, roadStreetEdge; // the one road colour of street levels
    QColor roadPath;                   // walking and cycling paths
    QColor rail, railGap;              // railway symbol: line and its light bands
    QColor routeAlt, routeShort, routeAny; // routes with fewer signals, of least distance, on all roads; `route` is the fastest
    QColor asphalt, haze;              // tilted navigation: road surface with known lanes, far distance
};
// 与界面主题分开的地图配色：浅色底、蓝色水面、黄色主干道；深色为同一色相的夜间版本。
MapColors mapColors(bool dark);
}
