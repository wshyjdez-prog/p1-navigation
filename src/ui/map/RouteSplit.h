#pragma once
#include <QPointF>
#include <QVector>
#include <optional>
namespace p1::ui {
// Where the vehicle is on the route: between points[segment] and points[segment+1].
struct RouteSplit { int segment=0; QPointF point; };
// Nearest route point to the vehicle among those whose remaining distance fits
// the navigation's own value, so a road driven twice splits at the right pass.
// Coordinates are longitude/latitude; empty for unusable input.
std::optional<RouteSplit> splitRoute(const QVector<QPointF>& route,QPointF vehicle,double remainingM);
// The part still to drive, starting at the split point.
QVector<QPointF> routeAhead(const QVector<QPointF>& route,const RouteSplit& split);
}
