#include "FollowCamera.h"
#include "TilePyramid.h"
#include <QLineF>
namespace p1::ui {
using renderer::MapCamera;
namespace {
double turn(double from,double to) {return std::remainder(to-from,360.);} // shortest way, degrees
double wrap(double degrees) {const double d=std::fmod(degrees,360.);return d<0?d+360:d;}
double heading(QPointF d) {return wrap(std::atan2(d.x(),d.y())*180/std::acos(-1.));}
constexpr double kJump=800;       // farther than this is a new place, not a movement
constexpr double kBackwards=20;   // matched positions jitter along the road
constexpr double kTurnTime=.35,kZoomTime=1.5; // seconds
}
void VehicleTrack::reset() {*this={};}
QPointF VehicleTrack::pointAt(double along,int* segment) const {
    along=std::clamp(along,0.,length_.back());
    const int i=std::clamp(int(std::upper_bound(length_.cbegin(),length_.cend(),along)-length_.cbegin())-1,0,int(world_.size())-2);
    if(segment)*segment=i;
    const double part=length_[i+1]-length_[i];
    return part>0?world_[i]+(world_[i+1]-world_[i])*((along-length_[i])/part):world_[i];
}
VehicleTrack::Place VehicleTrack::place(double now) const {
    const double t=duration_>0?std::clamp((now-start_)/duration_,0.,1.):1.;
    if(!toAlong_)return {from_+(to_-from_)*t,{}};
    const double along=*fromAlong_+(*toAlong_-*fromAlong_)*t;return {pointAt(along)+offset_*(1-t),along};
}
void VehicleTrack::setRoute(const QVector<QPointF>& route,double now) {
    if(route==route_)return;
    // Stay where we are until the next position on the new route.
    if(valid_){from_=to_=place(now).world;fromAlong_.reset();toAlong_.reset();duration_=0;}
    route_=route;world_.clear();length_.clear();if(route.size()<2)return;
    world_.reserve(route.size());length_.reserve(route.size());
    for(const auto& geo:route){const auto p=mapProject(geo);length_.append(world_.isEmpty()?0:length_.back()+QLineF(world_.back(),p).length());world_.append(p);}
}
void VehicleTrack::add(QPointF geo,const std::optional<RouteSplit>& split,double bearing,double now) {
    const auto target=mapProject(geo);std::optional<double> along;
    if(split&&split->segment>=0&&split->segment+1<world_.size())
        along=std::min(length_[split->segment]+QLineF(world_[split->segment],mapProject(split->point)).length(),length_[split->segment+1]);
    const auto here=valid_?place(now):Place{target,along};
    if(valid_){interval_=.5*interval_+.5*std::clamp(now-lastAdd_,.2,2.5);}
    const bool jump=!valid_||QLineF(here.world,target).length()>kJump;
    from_=jump?target:here.world;to_=target;fromAlong_.reset();toAlong_.reset();offset_={};
    if(along) {
        double begin=*along;
        if(!jump)begin=here.along?*here.along:std::max(0.,*along-QLineF(here.world,pointAt(*along)).length());
        if(begin>*along&&begin-*along<kBackwards)along=begin; // wait instead of rolling back
        fromAlong_=begin;toAlong_=along;if(!jump)offset_=here.world-pointAt(begin);
    }
    // A little longer than the time to the next position: the icon never stops in between.
    start_=lastAdd_=now;duration_=jump?0:1.15*interval_;
    if(jump){bearing_=wrap(bearing);lastPose_=now;}
    valid_=true;
}
std::optional<VehiclePose> VehicleTrack::pose(double now) {
    if(!valid_)return std::nullopt;
    const auto here=place(now);VehiclePose out;out.world=here.world;
    QPointF ahead;
    if(here.along) {
        // Direction of the road just around the vehicle, so corners are turned through.
        ahead=pointAt(*here.along+10)-pointAt(*here.along-6);
        int segment=0;const auto p=pointAt(*here.along,&segment);out.onRoute=RouteSplit{segment,mapUnproject(p)};
    } else if(QLineF(from_,to_).length()>4)ahead=to_-from_;
    if(std::hypot(ahead.x(),ahead.y())>.5)bearing_=wrap(bearing_+turn(bearing_,heading(ahead))*(1-std::exp(-std::max(0.,now-lastPose_)/kTurnTime)));
    lastPose_=now;out.bearing=bearing_;return out;
}

void FollowCamera::start(const MapCamera& from,double now) {from_=from;start_=last_=now;goal_=0;}
MapCamera FollowCamera::behind(const VehiclePose& vehicle,double worldPerPixel,double pitch,QSize size) {
    const QSizeF world=QSizeF(size)*worldPerPixel;
    MapCamera camera{QRectF(QPointF(-world.width()/2,-world.height()/2),world),size,pitch,vehicle.bearing};
    camera.view.translate(vehicle.world-camera.ground({size.width()/2.,size.height()*kVehicleY}));return camera;
}
MapCamera FollowCamera::update(const VehiclePose& vehicle,double speed,double metresPerUnit,double pitch,QSize size,double now) {
    const double wanted=resolution(speed);
    if(goal_<=0)goal_=resolution_=wanted;
    if(std::abs(wanted/goal_-1)>.12)goal_=wanted; // small speed changes keep the scale
    resolution_*=std::pow(goal_/resolution_,1-std::exp(-std::max(0.,now-last_)/kZoomTime));
    last_=now;auto camera=behind(vehicle,resolution_*zoom_/metresPerUnit,pitch,size);
    if(!from_)return camera;
    const double x=(now-start_)/kTransition;if(x>=1){from_.reset();return camera;}
    const double t=x*x*(3-2*x);const auto& a=*from_;
    const double width=a.view.width()*std::pow(camera.view.width()/a.view.width(),t),height=width*size.height()/size.width();
    const auto centre=a.view.center()+(camera.view.center()-a.view.center())*t;
    return {QRectF(centre-QPointF(width/2,height/2),QSizeF(width,height)),size,a.pitch+(camera.pitch-a.pitch)*t,wrap(a.bearing+turn(a.bearing,camera.bearing)*t)};
}
}
