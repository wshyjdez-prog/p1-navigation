// mtrial export <cache> <area> <lat> <lon> <radiusKm> <routes> <seed> <outdir>   tracks + local matcher
// mtrial snap <cache> <area> <lat> <lon> <radiusKm> <outdir> <in.csv> <out.csv>  local route-prior layer on external HMM points
#include "algorithms/fmm/FmmClient.h"
#include "algorithms/fmm/ResidentFmmSession.h"
#include "algorithms/progress/RouteProgress.h"
#include "algorithms/progress/RouteSnapPrior.h"
#include "algorithms/qt/FmmMapMatcher.h"
#include "app/NavigationRuntime.h"
#include "app/NavigationWorkflow.h"
#include "contracts/ImportedDataset.h"
#include "data/osmx/OsmxDataset.h"
#include "navigation/GpsDriftModel.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QFile>
#include <QTimer>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>
using namespace p1; using algorithms::RouteStatus; namespace rm=algorithms::roadmodel; using MP=algorithms::model::MetricPoint;
using Clock=std::chrono::steady_clock; static double ms(Clock::time_point a){return std::chrono::duration<double,std::milli>(Clock::now()-a).count();}
struct Track{std::string run,kind,prof;std::vector<MP> plan,truth;std::vector<quint64> truthEdges;struct F{MP t,o;double olon,olat,acc;quint64 edge;};std::vector<F> f;};
static double len(const std::vector<MP>&g){double s=0;for(size_t i=1;i<g.size();++i)s+=std::hypot(g[i].x_m-g[i-1].x_m,g[i].y_m-g[i-1].y_m);return s;}
int main(int argc,char**argv){QCoreApplication qapp(argc,argv);algorithms::ResidentFmmExitDrain drain;
 const std::string mode=argv[1],area=argv[3];const double la=atof(argv[4]),lo=atof(argv[5]),r=atof(argv[6]);
 const double dy=r*1000/111195.08,dx=dy/std::cos(la*M_PI/180);auto t0=Clock::now();
 auto ds=data::ImportedDataset(argv[2]).roads({la-dy,lo-dx,la+dy,lo+dx,true});auto net=app::NavigationWorkflow::buildNetwork(ds,{},1000000,2000000);
 const auto car=app::NavigationWorkflow::drivingGraph(*net,{});const auto&G=net->graph();fprintf(stderr,"%s load+build %.0f ms nodes %zu edges %zu car %zu\n",area.c_str(),ms(t0),G.nodes.size(),G.edges.size(),car.edges.size());
 auto proj=[&](double lat,double lon){auto p=net->project({lon,lat});return MP{p.x(),p.y()};};
 auto geo=[&](MP p){return net->unproject({p.x_m,p.y_m});};
 if(mode=="snap"){const std::string dir=argv[7];std::map<std::string,std::shared_ptr<const algorithms::RouteProgressIndex>> idx;
  {std::map<std::string,std::vector<MP>> g;QFile f((dir+"/"+area+".plan.csv").c_str());f.open(QIODevice::ReadOnly);f.readLine();while(!f.atEnd()){auto c=f.readLine().trimmed().split(',');g[c[0].toStdString()].push_back({c[1].toDouble(),c[2].toDouble()});}for(auto&k:g)idx[k.first]=algorithms::buildRouteProgressIndex(k.second);}
  QFile in(argv[8]),out(argv[9]);in.open(QIODevice::ReadOnly);out.open(QIODevice::WriteOnly);in.readLine();out.write("run,i,x,y,ms\n"); // run,i,ox,oy,acc,hx,hy (hx empty = no match)
  std::string cur;algorithms::RouteSnapState st;std::vector<algorithms::FmmPoint> w;std::vector<std::optional<double>> acc;
  while(!in.atEnd()){auto c=in.readLine().trimmed().split(',');std::string run=c[0].toStdString();if(run!=cur){cur=run;st={};w.clear();acc.clear();}
   w.push_back({c[2].toDouble(),c[3].toDouble()});acc.push_back(c[4].toDouble());if(w.size()>16){w.erase(w.begin());acc.erase(acc.begin());}
   if(c[5].isEmpty()){continue;}
   algorithms::RouteSnapInput s{w.back().x,w.back().y,c[5].toDouble(),c[6].toDouble(),{},{},*algorithms::adaptiveWindowParameters({},acc).gpsError};const auto&o=w[w.size()>=4?w.size()-4:0];s.motionX=w.back().x-o.x;s.motionY=w.back().y-o.y;
   auto t=Clock::now();auto d=algorithms::applyRouteSnap(*idx.at(run),s,st);double e=ms(t);double x=s.hmmX,y=s.hmmY;if(d){x=d->x;y=d->y;st=d->next;}
   out.write(QString("%1,%2,%3,%4,%5\n").arg(run.c_str()).arg(c[1].toInt()).arg(x,0,'f',3).arg(y,0,'f',3).arg(e,0,'f',4).toUtf8());}
  return 0;}
 const int routes=atoi(argv[7]);const unsigned seed=atoi(argv[8]);const std::string dir=argv[9];
 auto open=[&](const char*n){auto*f=fopen((dir+"/"+area+n).c_str(),"w");return f;};
 {auto*f=open(".nodes.csv");fputs("idx,lon,lat,x,y\n",f);for(size_t i=0;i<G.nodes.size();++i){auto&n=ds->nodeAt(quint32(i));fprintf(f,"%zu,%.9f,%.9f,%.4f,%.4f\n",i+1,n.lon,n.lat,G.nodes[i].position.x_m,G.nodes[i].position.y_m);}fclose(f);
  f=open(".edges.csv");fputs("id,from,to,len,way\n",f);for(auto&e:car.edges)fprintf(f,"%llu,%llu,%llu,%.6f,%lld\n",(unsigned long long)e.id.value,(unsigned long long)e.from.value,(unsigned long long)e.to.value,e.length_m,(long long)ds->wayAt(ds->edgeAt(quint32(e.id.value-1)).way).id);fclose(f);f=open(".alledges.csv");fputs("id,from,to\n",f);for(auto&e:G.edges)fprintf(f,"%llu,%llu,%llu\n",(unsigned long long)e.id.value,(unsigned long long)e.from.value,(unsigned long long)e.to.value);fclose(f);}
 // ---- tracks
 std::mt19937 rng(seed);std::uniform_real_distribution<double>u(-.85,.85);std::vector<Track> tracks;int made=0;
 auto fix_=[&](algorithms::RoutePath&p){p.geometry.clear();for(auto n:p.nodes)p.geometry.push_back(G.nodes[size_t(n.value-1)].position);};
 auto node=[&](bool origin){return net->model->snap({la+u(rng)*dy,lo+u(rng)*dx},rm::Profile::Driving,origin,300);};
 for(int tries=0;made<routes&&tries<2000;++tries){auto a=node(true),b=node(false);if(!a||!b||*a==*b)continue;auto p=net->model->route(*a,*b,rm::Profile::Driving);fix_(p);
  if(p.status!=RouteStatus::Success||p.total_distance_m<1500||p.total_distance_m>3500||p.geometry.size()!=p.edges.size()+1)continue;
  // deviation: leave the plan at half way for another destination
  std::vector<MP> dg;std::vector<quint64> de;{const size_t m=p.edges.size()/2;auto pi=algorithms::buildRouteProgressIndex(p.geometry);for(int k=0;k<60&&dg.empty();++k){auto c=node(false);if(!c)continue;auto q=net->model->route(quint32(p.nodes[m].value-1),*c,rm::Profile::Driving,{},p.edges[m-1]);fix_(q);if(q.status!=RouteStatus::Success||q.total_distance_m<600||q.total_distance_m>2000||q.geometry.size()!=q.edges.size()+1)continue;
    double far=0;int n60=0;for(auto&v:q.geometry){double d=algorithms::measureRouteProgress(*pi,v.x_m,v.y_m)->distanceM;far=std::max(far,d);n60+=d>60;}if(far<150||n60<5)continue;
    dg.assign(p.geometry.begin(),p.geometry.begin()+m);dg.insert(dg.end(),q.geometry.begin(),q.geometry.end());for(size_t i=0;i<m;++i)de.push_back(p.edges[i].value);for(auto e:q.edges)de.push_back(e.value);}}
  if(dg.empty())continue;++made;std::vector<quint64> pe;for(auto e:p.edges)pe.push_back(e.value);
  for(int dev=0;dev<2;++dev)for(int urban=0;urban<2;++urban){Track t;t.kind=dev?"deviate":"follow";t.prof=urban?"urban":"default";t.run=area+"-"+std::to_string(made)+"-"+t.kind+"-"+t.prof;t.plan=p.geometry;t.truth=dev?dg:p.geometry;t.truthEdges=dev?de:pe;
   navigation::GpsDriftModel gps(seed*1000+made*10+urban,urban?navigation::GpsDriftParameters::urbanCanyon():navigation::GpsDriftParameters{});
   const double L=len(t.truth);size_t s=0;double before=0;for(double d=0;d<=L&&t.f.size()<250;d+=11){double sl;while(true){sl=std::hypot(t.truth[s+1].x_m-t.truth[s].x_m,t.truth[s+1].y_m-t.truth[s].y_m);if(before+sl>=d||s+2>=t.truth.size())break;before+=sl;++s;}
     const double f=sl>0?std::min(1.,(d-before)/sl):0;MP q{t.truth[s].x_m+f*(t.truth[s+1].x_m-t.truth[s].x_m),t.truth[s].y_m+f*(t.truth[s+1].y_m-t.truth[s].y_m)};auto g=geo(q);navigation::GpsFix fix;if(!gps.sample(g.y(),g.x(),1,fix))return 3;
     t.f.push_back({q,proj(fix.latitudeDeg,fix.longitudeDeg),fix.longitudeDeg,fix.latitudeDeg,fix.horizontalAccuracyM,t.truthEdges[s]});}
   tracks.push_back(std::move(t));}}
 {auto*f=open(".tracks.csv"),*p=open(".plan.csv"),*q=open(".truth.csv");fputs("run,kind,profile,i,tx,ty,ox,oy,olon,olat,acc,edge\n",f);fputs("run,x,y\n",p);fputs("run,x,y,edge\n",q);for(auto&t:tracks){for(size_t i=0;i<t.f.size();++i){auto&x=t.f[i];fprintf(f,"%s,%s,%s,%zu,%.3f,%.3f,%.3f,%.3f,%.9f,%.9f,%.2f,%llu\n",t.run.c_str(),t.kind.c_str(),t.prof.c_str(),i,x.t.x_m,x.t.y_m,x.o.x_m,x.o.y_m,x.olon,x.olat,x.acc,(unsigned long long)x.edge);}
   for(auto&v:t.plan)fprintf(p,"%s,%.3f,%.3f\n",t.run.c_str(),v.x_m,v.y_m);for(size_t i=0;i<t.truth.size();++i)fprintf(q,"%s,%.3f,%.3f,%llu\n",t.run.c_str(),t.truth[i].x_m,t.truth[i].y_m,(unsigned long long)(i<t.truthEdges.size()?t.truthEdges[i]:0));}fclose(f);fclose(p);fclose(q);}
 const bool live=qgetenv("PART")!="batch";
 // ---- local live matcher (production settings), snap on / off
 if(live){t0=Clock::now();auto prep=app::prepareMatchingNetwork(*net,car,net->version+"/car",{},{},{},120000,300);fprintf(stderr,"%s live prepare %.0f ms (ubodt %.0f)\n",area.c_str(),ms(t0),prep.ubodtMs);
 algorithms::FmmCoordinateTransform tr;tr.toNetwork=[&](const contracts::GeoCoordinate&c){auto p=net->project({c.longitudeDeg,c.latitudeDeg});return std::optional<algorithms::FmmPoint>{{p.x(),p.y()}};};tr.toWgs84=[&](algorithms::FmmPoint p){auto g=net->unproject({p.x,p.y});return std::optional<contracts::GeoCoordinate>{{contracts::CoordinateSystem::WGS84,g.y(),g.x(),{}}};};
 auto*f=open(".local.csv");fputs("variant,run,i,x,y,edge,ms\n",f);
 for(int snap=1;snap>=0;--snap){auto c=prep.config;c.candidates=48;c.reverseTolerance=.5;algorithms::FmmMapMatcher m(c,tr,qEnvironmentVariableIsSet("WINDOW")?qEnvironmentVariableIntValue("WINDOW"):16,nullptr,QCoreApplication::applicationDirPath()+"/p1-fmm-worker");m.setAdaptiveError(algorithms::FmmAdaptiveError{});m.setRouteSnap(snap);quint64 id=0;
  for(auto&t:tracks){m.setReferenceRoute(t.run.c_str(),std::make_shared<const std::vector<MP>>(t.plan));for(size_t i=0;i<t.f.size();++i){QEventLoop loop;std::optional<contracts::MapMatchResult> out;double e=0;auto s=Clock::now();
    auto k1=QObject::connect(&m,&algorithms::FmmMapMatcher::matchReady,[&](const contracts::MapMatchResult&r){out=r;e=ms(s);});auto k2=QObject::connect(&m,&algorithms::FmmMapMatcher::settled,&loop,[&](quint64 done){if(done==id)loop.quit();});
    contracts::MapMatchRequest q{++id,{contracts::CoordinateSystem::WGS84,t.f[i].olat,t.f[i].olon,{}},i,QString(t.run.c_str())};if(!m.requestMatch(q,t.f[i].acc)){fprintf(stderr,"rejected\n");return 4;}QTimer::singleShot(20000,&loop,&QEventLoop::quit);loop.exec();QObject::disconnect(k1);QObject::disconnect(k2);
    if(out&&out->matched){auto p=proj(out->matched->latitudeDeg,out->matched->longitudeDeg);const auto&pe=m.lastDetails()->batch.p0ObservationEdges;fprintf(f,"%s,%s,%zu,%.3f,%.3f,%llu,%.3f\n",snap?"local":"fmm",t.run.c_str(),i,p.x_m,p.y_m,(unsigned long long)(pe.empty()?0:pe.back().value),e);}
    else {static std::map<std::string,int> seen;auto k=m.lastDetails()?std::to_string(int(m.lastDetails()->batch.status))+" "+m.lastDetails()->batch.message.toStdString()+" "+m.lastDetails()->batch.processLog.right(300).toStdString():"none";if(!seen[k]++)fprintf(stderr,"UNMATCHED %s %s #%zu: %s\n",snap?"local":"fmm",t.run.c_str(),i,k.c_str());}
    if(!(out&&out->matched))fprintf(f,"%s,%s,%zu,,,,%.3f\n",snap?"local":"fmm",t.run.c_str(),i,e);}}}
 fclose(f);return 0;}
 // ---- local batch matcher (track matching page): default parameters, all roads, 2000 m table; and tuned parameters
 const int delta=qEnvironmentVariableIntValue("DELTA");auto*f=open(".batch.csv");fputs("variant,run,i,x,y,edge,ms\n",f);t0=Clock::now();app::MatchingNetwork full;try{full=app::prepareMatchingNetwork(*net,G,net->version,{},{},{},170000,delta);}catch(const std::exception&e){fprintf(stderr,"%s batch delta %d prepare FAILED after %.0f ms: %s\n",area.c_str(),delta,ms(t0),e.what());return 5;}fprintf(stderr,"%s batch prepare %.0f ms (ubodt %.0f)\n",area.c_str(),ms(t0),full.ubodtMs);
 for(int v=0;v<(qEnvironmentVariableIsSet("ONLY")?1:2);++v){auto c=full.config;if(v){c.candidates=48;c.gpsError=10;c.radius=100;c.reverseTolerance=.5;}
  for(auto&t:tracks){if(t.kind!="follow")continue;std::vector<algorithms::FmmPoint> p;for(auto&x:t.f)p.push_back({x.o.x_m,x.o.y_m});auto s=Clock::now();auto b=algorithms::runFmm(c,p);double e=ms(s);for(size_t i=0;i<p.size();++i)if(b.status==algorithms::FmmStatus::Matched&&i<b.projectedPoints.size())fprintf(f,"%s,%s,%zu,%.3f,%.3f,%llu,%.3f\n",v?"batch-tuned":"batch",t.run.c_str(),i,b.projectedPoints[i].x,b.projectedPoints[i].y,(unsigned long long)b.p0ObservationEdges[i].value,e);else fprintf(f,"%s,%s,%zu,,,,%.3f\n",v?"batch-tuned":"batch",t.run.c_str(),i,e);}}
 fclose(f);fprintf(stderr,"%s done tracks %zu\n",area.c_str(),tracks.size());return 0;}
