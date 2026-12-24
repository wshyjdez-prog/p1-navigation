#include "RoutePlanning.h"

#include "DrivingCosts.h"
#include "NavigationRuntime.h"
#include "contracts/ImportedDataset.h"
#include "data/osmx/OsmxTypes.h"

#include <algorithm>
#include <cmath>

namespace p1::app {
namespace {
void check(const std::shared_ptr<std::atomic_bool>& c) {
    if(c && c->load()) throw std::runtime_error("已取消");
}
}

WorkflowResult planRoute(const ImportResult& entry,const std::shared_ptr<const RoadNetwork>& whole,
    const RoutePlanRequest& request,const std::shared_ptr<std::atomic_bool>& c) {
    const auto start=request.start,end=request.end;const auto mode=request.mode;const auto algorithm=request.algorithm;const auto& known=request.known;
    if(!std::isfinite(start.x())||!std::isfinite(start.y())||!std::isfinite(end.x())||!std::isfinite(end.y())||
        std::abs(start.x())>180||std::abs(end.x())>180||std::abs(start.y())>85||std::abs(end.y())>85)
        throw RoutePlanError(RoutePlanFailure::InvalidPoints,"起终点必须是有效 WGS84 经纬度（非极地）");
    const bool regional=entry.sourceFormat!=QLatin1String("osmx");
    auto n=known?known->network:regional?nullptr:whole;
    auto area=known?known->area:data::OsmxBounds{};
    // Endpoint rectangle plus `margin` metres on every side.
    auto around=[&](double margin)->data::OsmxBounds{
        const double dy=margin/111195.08,dx=dy/std::cos((start.y()+end.y())*.5*std::acos(-1.)/180.);
        return {std::max(-85.,std::min(start.y(),end.y())-dy),std::max(-180.,std::min(start.x(),end.x())-dx),
                std::min(85.,std::max(start.y(),end.y())+dy),std::min(180.,std::max(start.x(),end.x())+dx),true};};
    // Long routes exceed the full-detail limits (0.3°x0.5° / 250k nodes);
    // they fall back to the tiered network below instead of failing here.
    QString detailedLimit;
    if(regional&&!known) {
        // Always the same area for the same endpoints, never the roads that happen to
        // be on the map: otherwise the route would depend on what was viewed before,
        // and the server and this program could answer differently.
        // 3 km (chosen by member 1 on 2026-12-24) is enough to find the bridge or main
        // road most routes need, by distance and by time (NAVIT-20261224-1-planning-area-02,
        // DEC-20261224-1-route-options-01), so all route modes use the same area.
        // Long routes that only fit the limits with 1 km keep the full-detail network.
        for(const double margin:{3000.,1000.}) {
            area=around(margin);
            try {
                const auto roads=data::ImportedDataset(entry.cachePath).roads(area,c,true);
                if(roads->wayCount()==0) throw RoutePlanError(RoutePlanFailure::NoRoadNearby,"起点和终点附近没有道路，请在地图数据范围内重选");
                n=NavigationWorkflow::buildNetwork(roads,c);detailedLimit.clear();
                break;
            }
            catch(const RoutePlanError&) { throw; }
            catch(const std::exception& e) { if(c&&c->load()) throw; detailedLimit=QString::fromUtf8(e.what()); n.reset(); }
        }
    }
    const bool driving=isDriving(mode);
    auto attempt=[&](const RoadNetwork& net){return planOnSnapshot(net,net.graph(),mode,start,end,c,algorithm);};
    algorithms::RoutePath path;
    if(n) path=attempt(*n); else path.status=algorithms::RouteStatus::Unreachable;
    // A route may have to leave the loaded rectangle (round a lake, to a
    // bridge, through a one-way system). When no directed path exists, the
    // standard-OSM area grows 4 -> 8 km beyond the endpoints and A*
    // runs again, until the network size limit of buildNetwork is reached.
    double expandedTo=known?known->expandedToM:0;QString stopped;
    for(double margin:{4000.,8000.}) {
        if(!regional||!n||path.status!=algorithms::RouteStatus::Unreachable) break;
        check(c);const auto wider=around(margin);
        std::shared_ptr<const RoadNetwork> bigger;
        try { bigger=NavigationWorkflow::buildNetwork(data::ImportedDataset(entry.cachePath).roads(wider,c),c); }
        catch(const std::exception& e) { if(c&&c->load()) throw; stopped=QString::fromUtf8(e.what()); break; }
        n=bigger;area=wider;expandedTo=margin;path=attempt(*n);
    }
    // Tiered fallback (DEC-20261111-1-long-route-01, after Navit's car
    // route_depth "4:25%,8:40000,18:10000"): every road within 3 km of each
    // endpoint, motorway..tertiary within 15 km, and in the endpoint box
    // grown by 25% of the distance (>= 5 km) motorway..primary, or only
    // motorway/trunk beyond 100 km. Same A*, same snapping and route mode.
    bool tiered=known&&known->tiered;
    if(regional&&path.status==algorithms::RouteStatus::Unreachable) {
        check(c);
        auto box=[&](QPointF p,double m)->data::OsmxBounds{const double dy=m/111195.08,dx=dy/std::cos(p.y()*std::acos(-1.)/180.);
            return {std::max(-85.,p.y()-dy),std::max(-180.,p.x()-dx),std::min(85.,p.y()+dy),std::min(180.,p.x()+dx),true};};
        const double distance=data::osmxDistanceMeters(start.y(),start.x(),end.y(),end.x());
        const QStringList local{"motorway","motorway_link","trunk","trunk_link","primary","primary_link","secondary","secondary_link","tertiary","tertiary_link"};
        QStringList corridor{"motorway","motorway_link","trunk","trunk_link"};
        if(distance<=100000) corridor<<"primary"<<"primary_link";
        const QVector<data::ImportedDataset::RoadLayer> layers{{box(start,3000),{}},{box(end,3000),{}},
            {box(start,15000),local},{box(end,15000),local},{around(std::max(5000.,distance*.25)),corridor}};
        std::shared_ptr<const RoadNetwork> tieredNet;
        try { tieredNet=NavigationWorkflow::buildNetwork(data::ImportedDataset(entry.cachePath).roadsLayered(layers,c),c,1000000,2000000); }
        catch(const std::exception& e) { if(c&&c->load()) throw; stopped=QString("分级路网也无法加载：")+QString::fromUtf8(e.what()); }
        if(tieredNet) {
            const auto tpath=attempt(*tieredNet);
            if(tpath.status==algorithms::RouteStatus::Success) {n=tieredNet;area=box(start,3000);path=tpath;tiered=true;}
            else if(path.message.empty()) path=tpath;
        }
    }
    if(path.status!=algorithms::RouteStatus::Success) {
        check(c); // a search that was stopped has found nothing out about the route
        QString detail=QString::fromStdString(path.message.empty()?std::string("no directed path between the supplied nodes"):path.message);
        if(!detailedLimit.isEmpty()) detail+=QString("（两点间全量路网超出限制：%1；已尝试分级路网）").arg(detailedLimit);
        if(expandedTo>0) detail+=QString("（规划区域已自动扩大到起终点外 %1 km 仍不连通%2）").arg(expandedTo/1000).arg(stopped.isEmpty()?QString():"，"+stopped);
        else if(!stopped.isEmpty()) detail+=QString("（无法继续扩大规划区域：%1）").arg(stopped);
        throw RoutePlanError(!detailedLimit.isEmpty()&&!stopped.isEmpty()?RoutePlanFailure::AreaTooLarge:RoutePlanFailure::NoRoute,"无法规划："+detail);
    }
    if(path.geometry.size()<2) throw RoutePlanError(RoutePlanFailure::PointsTooClose,"起终点吸附到同一节点，请拉开距离");
    WorkflowResult r; r.ok=true; r.network=n; r.loadedArea=area;r.distanceM=path.total_distance_m; r.algorithmMs=path.elapsed_ms; r.count=int(path.edges.size());
    r.route=geographicRoute(*n,path.geometry);
    r.routeGeometry=std::make_shared<const std::vector<algorithms::model::MetricPoint>>(std::move(path.geometry));
    r.origin=start;r.destination=end;
    r.travelSeconds=path.travel_seconds;
    if(driving&&hasTrafficSignals(entry,whole?whole->roads.get():nullptr)) r.signalJunctions=path.signal_junctions;
    r.routeMode=mode;r.tiered=tiered;r.expandedToM=expandedTo;
    r.message=QString("%1 · %5 路线 %2 m · %3 条边；两端 500 m 内吸附，遵循单行线/通行限制%4").arg(routeModeName(mode)).arg(r.distanceM,0,'f',1).arg(r.count)
        .arg(driving?"，不含人行道/步道/台阶等非机动车道路（参照 Navit 车辆配置），并遵守数据中标注的转向限制":"",QString::fromUtf8(path.algorithm));
    r.algorithm=QString::fromUtf8(path.algorithm);
    r.notice=QString::fromStdString(path.message);
    if(!r.notice.isEmpty()) r.message+=QString("；注意：%1").arg(r.notice);
    if(algorithm!=RouteAlgorithm::AStar&&path.algorithm==std::string("A*"))
        r.message+=n->model->prepared(algorithm,routeProfile(mode))
            ?QString("；%1 无法回答本次查询，由 A* 计算").arg(routeAlgorithmName(algorithm))
            :QString("；%1 尚未准备好，本次由 A* 计算").arg(routeAlgorithmName(algorithm));
    if(tiered) r.message+=QString("；远距离：按 Navit route_depth 方式分级加载（两端 3 km 全部道路、15 km 内三级路以上、走廊内主干道），中段只走主干道，可能不是最优路线");
    else if(expandedTo>0) r.message+=QString("；路线需绕出原区域，规划区域已自动扩大到起终点外 %1 km").arg(expandedTo/1000);
    return r;
}
}
