// ntrial flow  <cache> <area> <lat> <lon> <r> <plan.csv> <fix.csv> <out.csv>  real NavigationWorkflow, 1 Hz fixes, reroute requests per track
// ntrial guide <cache> <area> <lat> <lon> <r> <plan.csv> <out.jsonl>          local guidance + road attributes per vertex
// ntrial scen  <out.jsonl>                                                     the same for the labelled scenarios of tests/GuidanceScenarios.h
#include "tests/GuidanceScenarios.h"
#include "app/NavigationRuntime.h"
#include "app/NavigationWorkflow.h"
#include "app/guidance/GuidanceAnnouncer.h"
#include "app/guidance/RouteGuidance.h"
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <cmath>
#include <map>
#include <set>
using namespace p1; using namespace p1::app::guidance;
template<class P> static bool wait(P p,int ms=30000){QElapsedTimer t;t.start();while(!p()){if(t.elapsed()>ms)return false;QCoreApplication::processEvents(QEventLoop::AllEvents|QEventLoop::WaitForMoreEvents,2);QThread::usleep(50);}return true;}
static std::vector<std::pair<QString,QVector<QPointF>>> plans(const char*file){std::vector<std::pair<QString,QVector<QPointF>>> v;QFile f(file);f.open(QIODevice::ReadOnly);while(!f.atEnd()){auto c=QString::fromUtf8(f.readLine()).trimmed().split(',');if(v.empty()||v.back().first!=c[0])v.push_back({c[0],{}});v.back().second.append({c[1].toDouble(),c[2].toDouble()});}return v;}
static QJsonObject dump(const app::RoadNetwork&net,const QString&name,const QVector<QPointF>&route){
 const auto&roads=*net.roads;QJsonObject o;o["name"]=name;QJsonArray pts,way,names,jn,mv;std::vector<int> id;using algorithms::roadmodel::Profile;
 static std::map<const void*,std::vector<std::set<quint32>>> cache;if(name.startsWith("S"))cache.clear();auto&adj=cache[&roads];if(adj.empty()){adj.resize(roads.nodeCount());const auto car=app::NavigationWorkflow::drivingGraph(net,{});for(auto&e:car.edges){adj[e.from.value-1].insert(quint32(e.to.value-1));adj[e.to.value-1].insert(quint32(e.from.value-1));}}
 for(auto&p:route){auto n=net.model->snap({p.y(),p.x()},Profile::General,true,.5);if(!n)n=net.model->snap({p.y(),p.x()},Profile::General,false,.5);id.push_back(n?int(*n):-1);pts.append(QJsonArray{p.x(),p.y()});jn.append(n&&adj[*n].size()>=3);}
 auto edge=[&](int a,int b){if(a<0||b<0)return -1;for(quint32 k=0;k<roads.outgoingEdgeCount(a);++k){auto&e=roads.edgeAt(roads.outgoingEdgeFirst(a)+k);if(int(e.to)==b)return int(e.way);}return -1;};
 for(size_t i=0;i+1<id.size();++i){int w=edge(id[i],id[i+1]);way.append(w);names.append(w<0?QString():roads.displayName(quint32(w)));}
 QElapsedTimer t;t.start();const auto g=buildRouteGuidance(&net,route,app::RouteMode::Driving);const double ms=t.nsecsElapsed()/1e6;
 for(auto&m:g.maneuvers)mv.append(QJsonObject{{"at",m.atM},{"turn",m.turnDeg},{"action",maneuverAction(m.kind)},{"road",m.roadName}});
 GuidanceAnnouncer an;an.reset(g,true,false);t.restart();int steps=0,said=0;for(double a=0;a<g.totalM;a+=11,++steps)said+=an.update(a).size();const double us=steps?t.nsecsElapsed()/1e3/steps:0;
 o["points"]=pts;o["way"]=way;o["names"]=names;o["junction"]=jn;o["maneuvers"]=mv;o["total"]=g.totalM;o["build_ms"]=ms;o["announce_us"]=us;o["said"]=said;return o;}
int main(int c,char**v){qputenv("QT_QPA_PLATFORM","offscreen");QApplication app(c,v);contracts::registerNavigationMetaTypes();const std::string mode=v[1];
 if(mode=="scen"){QFile o(v[2]);o.open(QIODevice::WriteOnly);for(auto&s:test::guidanceScenarios()){QTemporaryDir d;const auto file=d.filePath("r.osm");QFile f(file);f.open(QIODevice::WriteOnly);f.write(s.osm);f.close();const auto e=data::OsmImportParser(d.filePath("c")).parse(file,{},{},{});if(!e.ok)return 2;auto net=app::NavigationWorkflow::buildNetwork(data::ImportedDataset(e.cachePath).roads({30.49,114.29,30.52,114.32,true}));using algorithms::roadmodel::Profile;auto a=net->model->snap({s.start.y(),s.start.x()},Profile::Driving,true,500),z=net->model->snap({s.end.y(),s.end.x()},Profile::Driving,false,500);auto p=net->model->route(*a,*z,Profile::Driving);auto j=dump(*net,s.name,app::geographicRoute(*net,p.geometry));QJsonArray x;for(auto&m:s.expected)x.append(QJsonObject{{"at",m.atM},{"action",maneuverAction(m.kind)}});j["expected"]=x;o.write(QJsonDocument(j).toJson(QJsonDocument::Compact)+"\n");}return 0;}
 const double la=atof(v[4]),lo=atof(v[5]),r=atof(v[6]);
 if(mode=="guide"){const double dy=r*1000/111195.08,dx=dy/std::cos(la*M_PI/180);auto net=app::NavigationWorkflow::buildNetwork(data::ImportedDataset(v[2]).roads({la-dy,lo-dx,la+dy,lo+dx,true}),{},1000000,2000000);QFile o(v[8]);o.open(QIODevice::WriteOnly);for(auto&p:plans(v[7])){if(!p.first.endsWith("follow-default"))continue;o.write(QJsonDocument(dump(*net,p.first,p.second)).toJson(QJsonDocument::Compact)+"\n");}return 0;}
 app::NavigationWorkflow flow;bool done=false,ok=false;QObject::connect(&flow,&app::NavigationWorkflow::completed,[&](const QString&,bool s){done=true;ok=s;});
 flow.load(data::ImportedDataset(v[2]).summary(),la,lo,r);if(!wait([&]{return done;})||!ok){fprintf(stderr,"load failed %s\n",flow.status().toUtf8().constData());return 2;}flow.setRouteMode(app::RouteMode::Driving);
 std::map<QString,std::vector<std::array<double,4>>> fx;{QFile f(v[8]);f.open(QIODevice::ReadOnly);while(!f.atEnd()){auto q=QString::fromUtf8(f.readLine()).trimmed().split(',');fx[q[0]].push_back({q[1].toDouble(),q[2].toDouble(),q[3].toDouble(),q[4].toDouble()});}}
 FILE*o=fopen(v[9],"w");fputs("run,i,event,detail\n",o);int at=0;QString run;
 QObject::connect(&flow,&app::NavigationWorkflow::navigationRerouteRequested,[&](const contracts::RerouteRequest&){fprintf(o,"%s,%d,request,\n",run.toUtf8().constData(),at);});
 QObject::connect(&flow,&app::NavigationWorkflow::navigationRerouteFinished,[&](const contracts::RoutePlanResult&,const QString&e){QString d=e;if(e.isEmpty()){ // first place where the new route turns back on itself
   const auto&r=flow.state().route;double at2=0,turn=-1;auto v=[&](int i){return QPointF((r[i+1].x()-r[i].x())*std::cos(r[i].y()*M_PI/180),r[i+1].y()-r[i].y());};
   for(int i=0;i+2<r.size();++i){auto a=v(i),b=v(i+1);at2+=std::hypot(a.x(),a.y())*111320;const double ang=std::abs(std::atan2(a.x()*b.y()-a.y()*b.x(),a.x()*b.x()+a.y()*b.y()))*180/M_PI;if(ang>=160){turn=at2;break;}}
   d=QString("turnback %1 length %2").arg(turn,0,'f',0).arg(flow.state().distanceM,0,'f',0);}
  fprintf(o,"%s,%d,%s,%s\n",run.toUtf8().constData(),at,e.isEmpty()?"applied":"rejected",d.toUtf8().constData());});
 quint64 seq=0;qint64 base=1767225600000;for(auto&p:plans(v[7])){run=p.first;done=false;flow.plan(p.second.front(),p.second.back());if(!wait([&]{return done;})||!ok){fprintf(o,"%s,-1,planfail,\n",run.toUtf8().constData());continue;}
  // same route as the recorded plan?
  double far=0;for(auto&a:p.second){double b=1e9;for(auto&q:flow.state().route)b=std::min(b,std::hypot((a.x()-q.x())*111320*std::cos(a.y()*M_PI/180),(a.y()-q.y())*111320));far=std::max(far,b);}
  if(!flow.startNavigation(nullptr)||!wait([&]{return !flow.liveNavigation().preparing&&flow.liveNavigation().matchStatus;})){fprintf(o,"%s,-1,startfail,\n",run.toUtf8().constData());continue;}
  int m=0,on=0,offn=0,app0=-1;base+=1000000;for(auto&f:fx[run]){at=int(f[0]);contracts::PositionSample s;s.coordinate={contracts::CoordinateSystem::WGS84,f[2],f[1],{}};s.seq=++seq;s.timestampMs=base+at*1000;s.sessionId=1;s.horizontalAccuracyM=f[3];flow.locationUpdated(s);wait([&]{return flow.navigationTaskCount()==0;},8000);m+=bool(flow.liveNavigation().match);if(flow.liveNavigation().routeRevision>1){if(app0<0)app0=at;if(flow.liveNavigation().match)(flow.liveNavigation().offRoute?offn:on)++;}}
  fprintf(o,"%s,%d,end,matched %d applied %d after_on %d after_off %d revisions %d planoffset %.1f\n",run.toUtf8().constData(),at,m,app0,on,offn,int(flow.liveNavigation().routeRevision),far);flow.stopNavigation();wait([&]{return flow.navigationTaskCount()==0;},8000);}
 fclose(o);return 0;}
