#pragma once
#include "RouteSplit.h"
#include "pal/linux/renderer/MapCamera.h"
#include <QPointF>
#include <QVector>
#include <optional>

namespace p1::ui {
// Smooth motion of the vehicle icon between matched positions, which arrive
// about once a second. It only moves towards the newest matched position (along
// the route when both ends are on it) and never predicts beyond it, so the icon
// runs about one update behind. World coordinates are Web Mercator metres;
// times are seconds of any steady clock.
struct VehiclePose { QPointF world; double bearing=0; std::optional<RouteSplit> onRoute; };
class VehicleTrack {
public:
    void reset();
    // Longitude/latitude; the same route again costs nothing.
    void setRoute(const QVector<QPointF>& route,double now);
    // split: where the position is on the route, empty when it is off it.
    void add(QPointF geo,const std::optional<RouteSplit>& split,double bearing,double now);
    // Also turns the bearing towards the direction of travel; call it once per frame.
    std::optional<VehiclePose> pose(double now);
private:
    struct Place { QPointF world; std::optional<double> along; };
    Place place(double now) const;
    QPointF pointAt(double along,int* segment=nullptr) const;
    QVector<QPointF> route_,world_;QVector<double> length_; // length_[i]: from the start to world_[i]
    bool valid_=false;
    QPointF from_,to_;                      // straight leg
    std::optional<double> fromAlong_,toAlong_;QPointF offset_; // leg on the route; the offset fades out
    double start_=0,duration_=0,interval_=1,lastAdd_=0,lastPose_=0,bearing_=0;
};

// Camera that keeps the vehicle in the lower part of the screen, heading up.
class FollowCamera {
public:
    static constexpr double kVehicleY=.68;      // of the screen height
    static constexpr double kTransition=.8;     // seconds from another view to this one
    // Ground metres per pixel: more overview at speed.
    static double resolution(double speedMps) {return std::clamp(.35+.022*speedMps,.45,1.);}
    void start(const renderer::MapCamera& from,double now);
    void zoom(double factor) {zoom_=std::clamp(zoom_*factor,.3,12.);}
    void resetZoom() {zoom_=1;}
    double scale() const {return resolution_*zoom_;} // ground metres per pixel of the last update, 0 before
    // metresPerUnit: ground metres of one world metre here (cos latitude).
    renderer::MapCamera update(const VehiclePose& vehicle,double speedMps,double metresPerUnit,double pitch,QSize size,double now);
    static renderer::MapCamera behind(const VehiclePose& vehicle,double worldPerPixel,double pitch,QSize size);
private:
    std::optional<renderer::MapCamera> from_;
    double start_=0,last_=0,zoom_=1,goal_=0,resolution_=0;
};
}
