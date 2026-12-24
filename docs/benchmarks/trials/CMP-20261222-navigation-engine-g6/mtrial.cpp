#include "app/BatchMatching.h"
// mtrial export <cache> <area> <lat> <lon> <radiusKm> <routes> <seed> <outdir>   tracks + local matcher
// mtrial snap <cache> <area> <lat> <lon> <radiusKm> <outdir> <in.csv> <out.csv>  local route-prior layer on external HMM points
#include "algorithms/external/g5/HmmMatcher.h"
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
#include <queue>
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
 if(mode=="reach"){ // table rows per threshold: exact (all sources) and estimated from 200 evenly spaced sources
  std::map<quint64,size_t> ix;for(size_t i=0;i<G.nodes.size();++i)ix[G.nodes[i].id.value]=i;std::vector<std::vector<std::pair<int,double>>> adj(G.nodes.size());for(auto&e:G.edges){auto a=e.geometry[0],b=e.geometry[1];adj[ix[e.from.value]].push_back({int(ix[e.to.value]),std::hypot(a.x_m-b.x_m,a.y_m-b.y_m)});}
  const std::vector<double> D{300,500,750,1000,1500,2000};std::vector<double> dist(adj.size(),1e18);std::vector<int> touched;
  auto one=[&](int s,std::vector<double>&c){std::priority_queue<std::pair<double,int>,std::vector<std::pair<double,int>>,std::greater<>> q;dist[s]=0;touched.push_back(s);q.push({0,s});while(!q.empty()){auto [d,u]=q.top();q.pop();if(d>dist[u])continue;for(size_t k=0;k<D.size();++k)if(d<=D[k]&&u!=s)++c[k];for(auto&[v,w]:adj[u])if(d+w<=D.back()&&d+w<dist[v]){if(dist[v]>1e17)touched.push_back(v);dist[v]=d+w;q.push({d+w,v});}}for(int v:touched)dist[v]=1e18;touched.clear();};
  std::vector<double> ex(D.size()),es(D.size());auto t=Clock::now();size_t n=adj.size(),S=std::min<size_t>(200,n);for(size_t i=0;i<S;++i)one(int(i*n/S),es);double te=ms(t);const size_t step=std::max<size_t>(1,n/3000);size_t m=0;for(size_t i=0;i<n;i+=step,++m)one(int(i),ex);
  printf("%s nodes %zu edges %zu est %.0f ms |",area.c_str(),n,G.edges.size(),te);for(size_t k=0;k<D.size();++k)printf(" %g: %.1fM/%.1fM",D[k],es[k]*n/S/1e6,ex[k]*n/m/1e6);puts("");return 0;}
 if(mode=="core"){ // core <cache> <area> lat lon r <dir> <window> : ported HMM only, no route layer
  const std::string dir=argv[7];const size_t W=atoi(argv[8]);auto t=Clock::now();auto model=algorithms::g5::HmmModel::build(car);fprintf(stderr,"%s hmm build %.1f ms roads %zu\n",area.c_str(),ms(t),model->roadCount());
  auto*o=fopen((dir+"/"+area+".core"+argv[8]+".csv").c_str(),"w");fputs("variant,run,i,x,y,edge,ms\n",o);std::map<std::string,std::vector<MP>> plan;{QFile f((dir+"/"+area+".plan.csv").c_str());f.open(QIODevice::ReadOnly);f.readLine();while(!f.atEnd()){auto c=f.readLine().trimmed().split(',');plan[c[0].toStdString()].push_back({c[1].toDouble(),c[2].toDouble()});}}
  // plan.csv is rounded: restore exact node positions
  std::map<std::pair<qint64,qint64>,MP> exact;for(auto&n:G.nodes)exact[{qRound64(n.position.x_m*1000),qRound64(n.position.y_m*1000)}]=n.position;for(auto&k:plan)for(auto&v:k.second){auto it=exact.find({qRound64(v.x_m*1000),qRound64(v.y_m*1000)});if(it!=exact.end())v=it->second;}
  for(int pr=0;pr<2;++pr){QFile in((dir+"/"+area+".tracks.csv").c_str());in.open(QIODevice::ReadOnly);in.readLine();std::string cur;std::vector<algorithms::g5::HmmFix> w;algorithms::g5::RoutePrior prior;
   while(!in.atEnd()){auto c=in.readLine().trimmed().split(',');auto run=c[0].toStdString();if(run!=cur){cur=run;w.clear();prior=model->routePrior(plan[run]);if(prior.empty())fprintf(stderr,"no prior %s\n",run.c_str());}
    w.push_back({proj(c[9].toDouble(),c[8].toDouble()),std::clamp(c[10].toDouble(),5.,30.),qint64(c[3].toInt())*1000+1});if(w.size()>W)w.erase(w.begin());
    auto s=Clock::now();auto r=model->match(w,{},pr?&prior:nullptr);double e=ms(s);const char*n=pr?"core-prior":"core-acc";if(r.empty()||r.back().fix+1!=w.size())fprintf(o,"%s%s,%s,%s,,,,%.4f\n",n,argv[8],run.c_str(),c[3].constData(),e);else fprintf(o,"%s%s,%s,%s,%.3f,%.3f,%llu,%.4f\n",n,argv[8],run.c_str(),c[3].constData(),r.back().position.x_m,r.back().position.y_m,(unsigned long long)r.back().edge.value,e);}}
  fclose(o);return 0;}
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
  if(qEnvironmentVariableIsSet("ARRIVE")){ // plan ends at an inner node; "stop": drive the last 600 m and stand 12 s, "pass": drive on for 300 m
   std::vector<double> at{0};for(size_t i=1;i<p.geometry.size();++i)at.push_back(at.back()+std::hypot(p.geometry[i].x_m-p.geometry[i-1].x_m,p.geometry[i].y_m-p.geometry[i-1].y_m));
   size_t m=0;for(size_t i=2;i+1<at.size();++i)if(at[i]>=700&&at.back()-at[i]>=320){m=i;break;}if(!m)continue;++made;const double end=at[m];
   for(int pass=0;pass<2;++pass)for(int urban=0;urban<2;++urban){Track t;t.kind=pass?"pass":"stop";t.prof=urban?"urban":"default";t.run=area+"-"+std::to_string(made)+"-"+t.kind+"-"+t.prof;t.plan.assign(p.geometry.begin(),p.geometry.begin()+m+1);t.truth=p.geometry;for(auto e:p.edges)t.truthEdges.push_back(e.value);
    navigation::GpsDriftModel gps(seed*1000+made*10+urban,urban?navigation::GpsDriftParameters::urbanCanyon():navigation::GpsDriftParameters{});size_t sg=0;double before=0;int stood=0;const double off=std::uniform_real_distribution<double>(0,11)(rng);
    for(double d=std::max(0.,end-600)+off;;d+=11){if(!pass&&d>=end){d=end;if(stood++>=12)break;}if(pass&&d>end+300)break;double sl;while(true){sl=std::hypot(t.truth[sg+1].x_m-t.truth[sg].x_m,t.truth[sg+1].y_m-t.truth[sg].y_m);if(before+sl>=d||sg+2>=t.truth.size())break;before+=sl;++sg;}
      const double f=sl>0?std::min(1.,(d-before)/sl):0;MP q{t.truth[sg].x_m+f*(t.truth[sg+1].x_m-t.truth[sg].x_m),t.truth[sg].y_m+f*(t.truth[sg+1].y_m-t.truth[sg].y_m)};auto gg=geo(q);navigation::GpsFix fix;if(!gps.sample(gg.y(),gg.x(),1,fix))return 3;
      t.f.push_back({q,proj(fix.latitudeDeg,fix.longitudeDeg),fix.longitudeDeg,fix.latitudeDeg,fix.horizontalAccuracyM,t.truthEdges[sg]});printf("LEFT %s %zu %.2f\n",t.run.c_str(),t.f.size()-1,end-d);}
    tracks.push_back(std::move(t));}
   continue;}
  if(qEnvironmentVariableIsSet("UTURN")){ // drive the plan, turn round in the middle of a two-way road, drive back
   static std::map<std::pair<quint64,quint64>,quint64> by;if(by.empty())for(auto&e:car.edges)by[{e.from.value,e.to.value}]=e.id.value;
   std::vector<double> at{0};for(size_t i=1;i<p.geometry.size();++i)at.push_back(at.back()+std::hypot(p.geometry[i].x_m-p.geometry[i-1].x_m,p.geometry[i].y_m-p.geometry[i-1].y_m));
   std::map<quint64,int> deg;for(auto&k:by){++deg[k.first.first];}
   size_t m=0;for(size_t i=p.edges.size()-1;i>2&&!m;--i){if(at[i]<250||deg[p.nodes[i].value]!=2)continue;size_t j=i;while(j>0&&by.count({p.nodes[j].value,p.nodes[j-1].value}))--j;
     double room=1e9;for(size_t k=j;k<p.nodes.size();++k)if(deg[p.nodes[k].value]!=2)room=std::min(room,std::abs(at[k]-at[i]));if(at[i]-at[j]>=250&&room>=40)m=i;}
   if(!m)continue;++made;std::vector<MP> g(p.geometry.begin(),p.geometry.begin()+m+1);std::vector<quint64> te;for(size_t i=0;i<m;++i)te.push_back(p.edges[i].value);
   for(size_t i=m;i>0;--i){auto it=by.find({p.nodes[i].value,p.nodes[i-1].value});if(it==by.end())break;g.push_back(p.geometry[i-1]);te.push_back(it->second);}
   for(int urban=0;urban<2;++urban){Track t;t.kind="uturn";t.prof=urban?"urban":"default";t.run=area+"-"+std::to_string(made)+"-uturn-"+t.prof;t.plan=p.geometry;t.truth=g;t.truthEdges=te;navigation::GpsDriftModel gps(seed*1000+made*10+urban,urban?navigation::GpsDriftParameters::urbanCanyon():navigation::GpsDriftParameters{});
    const double turn=at[m],L=len(g);size_t sg=0;double before=0;for(double d=std::max(0.,turn-250);d<=std::min(L,turn+300);d+=11){double sl;while(true){sl=std::hypot(g[sg+1].x_m-g[sg].x_m,g[sg+1].y_m-g[sg].y_m);if(before+sl>=d||sg+2>=g.size())break;before+=sl;++sg;}
      const double f=sl>0?std::min(1.,(d-before)/sl):0;MP q{g[sg].x_m+f*(g[sg+1].x_m-g[sg].x_m),g[sg].y_m+f*(g[sg+1].y_m-g[sg].y_m)};auto gg=geo(q);navigation::GpsFix fix;if(!gps.sample(gg.y(),gg.x(),1,fix))return 3;t.f.push_back({q,proj(fix.latitudeDeg,fix.longitudeDeg),fix.longitudeDeg,fix.latitudeDeg,fix.horizontalAccuracyM,te[sg]});}
    fprintf(stderr,"UTURNAT %s %d\n",t.run.c_str(),int(std::ceil(std::min(turn,250.)/11)));tracks.push_back(std::move(t));}
   continue;}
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
 const auto core=qgetenv("CORE");std::shared_ptr<const algorithms::g5::HmmModel> hm;if(!core.isEmpty()){hm=algorithms::g5::HmmModel::build(car);}auto*f=open(core.isEmpty()?".local.csv":core=="b1"?".b1.csv":".b2.csv");fputs("variant,run,i,x,y,edge,ms\n",f);
 for(int snap=1;snap>=0;--snap){auto c=prep.config;c.candidates=48;c.reverseTolerance=.5;algorithms::FmmMapMatcher m(c,tr,qEnvironmentVariableIsSet("WINDOW")?qEnvironmentVariableIntValue("WINDOW"):16,nullptr,QCoreApplication::applicationDirPath()+"/p1-fmm-worker");m.setAdaptiveError(algorithms::FmmAdaptiveError{});m.setRouteSnap(snap);if(hm){if(!snap)break;m.setHmm(hm);}quint64 id=0;
  for(auto&t:tracks){m.setReferenceRoute(t.run.c_str(),std::make_shared<const std::vector<MP>>(t.plan));for(size_t i=0;i<t.f.size();++i){QEventLoop loop;std::optional<contracts::MapMatchResult> out;double e=0;auto s=Clock::now();
    auto k1=QObject::connect(&m,&algorithms::FmmMapMatcher::matchReady,[&](const contracts::MapMatchResult&r){out=r;e=ms(s);});auto k2=QObject::connect(&m,&algorithms::FmmMapMatcher::settled,&loop,[&](quint64 done){if(done==id)loop.quit();});
    contracts::MapMatchRequest q{++id,{contracts::CoordinateSystem::WGS84,t.f[i].olat,t.f[i].olon,{}},i,QString(t.run.c_str())};if(!m.requestMatch(q,t.f[i].acc,qint64(i)*1000+1)){fprintf(stderr,"rejected\n");return 4;}QTimer::singleShot(20000,&loop,&QEventLoop::quit);loop.exec();QObject::disconnect(k1);QObject::disconnect(k2);
    if(out&&out->matched){auto p=proj(out->matched->latitudeDeg,out->matched->longitudeDeg);const auto&pe=m.lastDetails()->batch.p0ObservationEdges;fprintf(f,"%s,%s,%zu,%.3f,%.3f,%llu,%.3f\n",core.isEmpty()?(snap?"local":"fmm"):core.constData(),t.run.c_str(),i,p.x_m,p.y_m,(unsigned long long)(pe.empty()?0:pe.back().value),e);}
    else {static std::map<std::string,int> seen;auto k=m.lastDetails()?std::to_string(int(m.lastDetails()->batch.status))+" "+m.lastDetails()->batch.message.toStdString()+" "+m.lastDetails()->batch.processLog.right(300).toStdString():"none";if(!seen[k]++)fprintf(stderr,"UNMATCHED %s %s #%zu: %s\n",snap?"local":"fmm",t.run.c_str(),i,k.c_str());}
    if(!(out&&out->matched))fprintf(f,"%s,%s,%zu,,,,%.3f\n",core.isEmpty()?(snap?"local":"fmm"):core.constData(),t.run.c_str(),i,e);}}}
 fclose(f);return 0;}
 // ---- local batch matcher (track matching page): default parameters, all roads, 2000 m table; and tuned parameters
 if(qEnvironmentVariableIsSet("PLAN")){ // as the app does it: plan, prepare and match every track separately
  const qint64 limit=qint64(qEnvironmentVariableIntValue("LIMITMB")>0?qEnvironmentVariableIntValue("LIMITMB"):768)*1024*1024;const int most=qEnvironmentVariableIntValue("MOST");int k=0;auto*f=open(".batch.csv");fputs("variant,run,i,x,y,edge,ms\n",f);
  for(auto&t:tracks){if(t.kind!="follow"||(qEnvironmentVariableIsSet("PROF")&&t.prof!=qgetenv("PROF").toStdString()))continue;if(most&&k++>=most)break;std::vector<algorithms::FmmPoint> p;for(auto&x:t.f)p.push_back({x.o.x_m,x.o.y_m});if(qEnvironmentVariableIntValue("STRIDE")>1){std::vector<algorithms::FmmPoint> z;for(size_t i=0;i<p.size();i+=qEnvironmentVariableIntValue("STRIDE"))z.push_back(p[i]);p=z;}if(p.size()>256)p.resize(256);
   auto s=Clock::now();double pl=0,pr=0,mm=0;int d=0;size_t nn=G.nodes.size();algorithms::FmmResult b;try{auto q=app::planBatchMatching(G,p,300,limit,{});pl=ms(s);d=q.ubodtDeltaM;if(q.nearby)nn=q.nearby->nodes.size();auto s2=Clock::now();auto m=app::prepareMatchingNetwork(*net,q.nearby?*q.nearby:G,net->version,{},{},{},120000,d);pr=ms(s2);m.config.candidates=48;s2=Clock::now();b=algorithms::runFmm(m.config,p);mm=ms(s2);}catch(const std::exception&e){b.message=e.what();}
   const bool ok=b.status==algorithms::FmmStatus::Matched;fprintf(stderr,"TRACK %s points %zu %s delta %d nodes %zu/%zu plan %.0f prepare %.0f match %.0f total %.0f ms %s\n",t.run.c_str(),p.size(),ok?"ok":"FAILED",d,nn,G.nodes.size(),pl,pr,mm,ms(s),b.message.left(120).toUtf8().constData());
   for(size_t i=0;i<p.size();++i)if(ok)fprintf(f,"new,%s,%zu,%.3f,%.3f,%llu,%.3f\n",t.run.c_str(),i,b.projectedPoints[i].x,b.projectedPoints[i].y,(unsigned long long)b.p0ObservationEdges[i].value,ms(s));else fprintf(f,"new,%s,%zu,,,,%.3f\n",t.run.c_str(),i,ms(s));}
  fclose(f);return 0;}
 const int delta=qEnvironmentVariableIntValue("DELTA");auto*f=open(".batch.csv");fputs("variant,run,i,x,y,edge,ms\n",f);t0=Clock::now();app::MatchingNetwork full;try{full=app::prepareMatchingNetwork(*net,G,net->version,{},{},{},170000,delta);}catch(const std::exception&e){fprintf(stderr,"%s batch delta %d prepare FAILED after %.0f ms: %s\n",area.c_str(),delta,ms(t0),e.what());return 5;}fprintf(stderr,"%s batch prepare %.0f ms (ubodt %.0f)\n",area.c_str(),ms(t0),full.ubodtMs);
 for(int v=0;v<6;++v){auto c=full.config;if(v==2||v==4)c.reverseTolerance=.5;if(v>=3)c.candidates=v==5?24:48;if(v==1){c.candidates=48;c.gpsError=10;c.radius=100;c.reverseTolerance=.5;}
  if(!qgetenv("VARS").contains(char('0'+v)))continue;for(auto&t:tracks){if(t.kind!="follow")continue;if(qEnvironmentVariableIsSet("PROF")&&t.prof!=qgetenv("PROF").toStdString())continue;std::vector<algorithms::FmmPoint> p;for(auto&x:t.f)p.push_back({x.o.x_m,x.o.y_m});auto s=Clock::now();auto b=algorithms::runFmm(c,p);double e=ms(s);if(b.status!=algorithms::FmmStatus::Matched)fprintf(stderr,"BATCHFAIL %s v%d %s\n",t.run.c_str(),v,b.message.toUtf8().constData());for(size_t i=0;i<p.size();++i)if(b.status==algorithms::FmmStatus::Matched&&i<b.projectedPoints.size())fprintf(f,"%s,%s,%zu,%.3f,%.3f,%llu,%.3f\n",(QByteArray("v")+char('0'+v)).constData(),t.run.c_str(),i,b.projectedPoints[i].x,b.projectedPoints[i].y,(unsigned long long)b.p0ObservationEdges[i].value,e);else fprintf(f,"%s,%s,%zu,,,,%.3f\n",(QByteArray("v")+char('0'+v)).constData(),t.run.c_str(),i,e);}}
 fclose(f);fprintf(stderr,"%s done tracks %zu\n",area.c_str(),tracks.size());return 0;}
