// 底部导航栏重画一次的耗时：选中一个页面，另一个悬停。只在切换页面、悬停和改大小时重画，不随地图每帧重画。
#include "ui/common/NavBar.h"
#include "ui/common/Theme.h"
#include <QtWidgets>
#include <algorithm>
#include <cstdio>
using namespace p1;
int main(int argc,char** argv){QApplication app(argc,argv);QApplication::setStyle("Fusion");ui::Theme theme;theme.apply(app);
 ui::NavBar bar;bar.setCompact(false);bar.place()->setText("hubei");bar.place()->setDetail(QStringLiteral("离线"));
 int i=0;for(auto [icon,text]:{std::pair{"map","地图"},{"star","收藏"},{"history","历史"},{"download","离线地图"},{"sliders","设置"}}){auto* b=new ui::NavButton(icon,QString::fromUtf8(text));b->setCheckable(true);b->setChecked(i==0);if(i==1)b->setAttribute(Qt::WA_UnderMouse);bar.add(b);++i;}
 bar.resize(1440,78);bar.ensurePolished();bar.grab();
 QImage out(bar.size()*2,QImage::Format_ARGB32_Premultiplied);out.setDevicePixelRatio(2);
 std::vector<double> ms;for(int n=0;n<600;++n){QElapsedTimer t;t.start();bar.render(&out);if(n>=100)ms.push_back(t.nsecsElapsed()/1e6);}
 std::sort(ms.begin(),ms.end());printf("底栏 %s median %.2f ms  P95 %.2f ms  n=%zu\n",argv[1],ms[ms.size()/2],ms[size_t(ms.size()*.95)],ms.size());return 0;}
