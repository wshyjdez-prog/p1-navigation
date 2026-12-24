#include "RouteSplit.h"
#include <algorithm>
#include <cmath>
namespace p1::ui {
std::optional<RouteSplit> splitRoute(const QVector<QPointF>& route,QPointF vehicle,double remainingM) {
    if(route.size()<2||!std::isfinite(remainingM)||!std::isfinite(vehicle.x())||!std::isfinite(vehicle.y()))return std::nullopt;
    constexpr double degree=111320.;const double radians=std::acos(-1.)/180;
    auto metres=[&](QPointF from,QPointF to){return QPointF((to.x()-from.x())*std::cos((from.y()+to.y())/2*radians)*degree,(to.y()-from.y())*degree);};
    double total=0;for(int i=1;i<route.size();++i){const auto d=metres(route[i-1],route[i]);total+=std::hypot(d.x(),d.y());}
    // The planar length differs from the geodesic one by well under 1 %.
    const double tolerance=30+.01*total;
    std::optional<RouteSplit> best;double bestDistance=0,left=total;
    for(int i=0;i+1<route.size();++i) {
        const auto d=metres(route[i],route[i+1]),v=metres(route[i],vehicle);const double length=std::hypot(d.x(),d.y());
        // Part of this segment whose remaining distance is within the tolerance.
        double low=0,high=1;
        if(length>0){low=std::clamp((left-remainingM-tolerance)/length,0.,1.);high=std::clamp((left-remainingM+tolerance)/length,0.,1.);}
        const bool fits=left-low*length<=remainingM+tolerance+1e-6&&left-high*length>=remainingM-tolerance-1e-6;
        if(fits) {
            const double t=length>0?std::clamp((v.x()*d.x()+v.y()*d.y())/(length*length),low,high):0;
            const double distance=std::hypot(v.x()-d.x()*t,v.y()-d.y()*t);
            if(!best||distance<bestDistance){best=RouteSplit{i,route[i]+(route[i+1]-route[i])*t};bestDistance=distance;}
        }
        left-=length;
    }
    return best;
}
QVector<QPointF> routeAhead(const QVector<QPointF>& route,const RouteSplit& split) {
    auto ahead=route.mid(split.segment+1);ahead.prepend(split.point);return ahead;
}
}
