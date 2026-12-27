// 行驶浮层重画一次的耗时（每帧地图更新都会触发）。
#include "ui/common/Theme.h"
#include "ui/map/MapOverlays.h"
#include <QtWidgets>
#include <algorithm>
#include <cstdio>
using namespace p1;using contracts::GuidanceKind;
int main(int argc,char** argv){QApplication app(argc,argv);QApplication::setStyle("Fusion");ui::Theme theme;theme.apply(app);
 QWidget w;w.resize(1440,810);
 auto* b=new ui::BrandChip(&w);b->setSource(QStringLiteral("模拟定位"),4);b->place({27,21,330,46});
 auto* g=new ui::GuidanceCard(&w);g->setGuidance(GuidanceKind::TurnRight,850,QStringLiteral("右转进入东湖路"),.4);g->place({27,87,396,153});
 auto* s=new ui::SpeedCard(&w);s->setSpeed(48,60);s->place({27,257,s->widthNeeded(),92});
 auto* l=new ui::LanePanel(&w);l->setLanes({"left","through","through;right","right"},GuidanceKind::TurnRight);l->place({500,27,l->widthNeeded(),87});
 auto* r=new ui::RoadChip(&w);r->setRoad(QStringLiteral("楚汉路"));r->place({650,700,r->widthNeeded(),46});
 auto* z=new ui::ToolPanel(&w);z->add("plus","a");z->add("minus","b");z->place({1350,500,57,114});
 auto* o=new ui::ToolPanel(&w);o->add("locate","c");o->place({1350,640,57,57});
 QImage out(w.size()*2,QImage::Format_ARGB32_Premultiplied);out.setDevicePixelRatio(2);w.ensurePolished();w.grab();
 std::vector<double> ms;for(int i=0;i<600;++i){QElapsedTimer t;t.start();w.render(&out);if(i>=100)ms.push_back(t.nsecsElapsed()/1e6);}
 std::sort(ms.begin(),ms.end());printf("%s median %.2f ms  P95 %.2f ms  n=%zu\n",argv[1],ms[ms.size()/2],ms[size_t(ms.size()*.95)],ms.size());return 0;}
