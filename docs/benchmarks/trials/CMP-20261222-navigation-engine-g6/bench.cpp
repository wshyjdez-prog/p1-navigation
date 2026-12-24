// bench <plan.csv dir>... : cost of one off-route decision; real plans and a 20,000-point route
#include "progress/RouteDeparture.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <map>
#include <string>
using namespace p1::algorithms;using MP=model::MetricPoint;using L=std::vector<MP>;
static void run(const char*name,const std::vector<L>&plans){for(auto rule:{DepartureRule::DistanceOnly,DepartureRule::WrongWay,DepartureRule::G6Evidence})for(int back=0;back<2;++back){std::vector<double> t;int off=0;for(auto&p:plans){RouteDeparture d(rule);d.setRoute(buildRouteProgressIndex(p),std::make_shared<const L>(p));std::vector<std::pair<MP,int>> at;for(size_t i=1;i<p.size();++i){double s=std::hypot(p[i].x_m-p[i-1].x_m,p[i].y_m-p[i-1].y_m);for(double k=0;k<s;k+=11)at.push_back({{p[i-1].x_m+k/s*(p[i].x_m-p[i-1].x_m),p[i-1].y_m+k/s*(p[i].y_m-p[i-1].y_m)},int(i)});}if(at.size()>4000)at.resize(4000);if(back)std::reverse(at.begin(),at.end());long ms=1;for(auto&[q,i]:at){auto a=p[i-1],b=p[i];if(back)std::swap(a,b);auto s=std::chrono::steady_clock::now();auto e=d.assess({q,q,a,b,ms+=1000});t.push_back(std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-s).count());off+=e.off;}}std::sort(t.begin(),t.end());printf("%-10s rule %d %s n %zu us median %.2f p95 %.2f max %.1f off %d\n",name,int(rule),back?"against":"along  ",t.size(),t[t.size()/2],t[size_t(.95*t.size())],t.back(),off);}}
int main(int c,char**v){std::map<std::string,L> m;for(int i=1;i<c;++i){std::ifstream f(v[i]);std::string l;std::getline(f,l);while(std::getline(f,l)){std::stringstream s(l);std::string r,x,y;std::getline(s,r,',');std::getline(s,x,',');std::getline(s,y,',');if(r.find("follow-default")!=r.npos)m[r].push_back({std::stod(x),std::stod(y)});}}std::vector<L> p;for(auto&k:m)p.push_back(k.second);run("real",p);L big;for(int i=0;i<20000;++i)big.push_back({i*20.,50*std::sin(i/30.)});run("20k-point",{big});}
