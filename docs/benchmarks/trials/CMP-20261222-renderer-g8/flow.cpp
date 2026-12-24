// Real map, real route, simulated navigation. Args: CACHE_DIR GEOMETRY SHOTDIR TAG LON1 LAT1 LON2 LAT2
#include "app/MainWindow.h"
#include "app/NavigationWorkflow.h"
#include "contracts/ImportedDataset.h"
#include "ui/common/Theme.h"
#include "ui/map/SimulatedDrive.h"
#include "ui/map/TilePyramid.h"
#include <QtTest>
#include <QAction>
#include <QPushButton>
#include <QComboBox>
#include <QDir>
using namespace p1;
static double q(std::vector<double> v,double p){if(v.empty())return -1;std::sort(v.begin(),v.end());return v[std::min(v.size()-1,size_t(std::ceil(p*v.size()))-1)];}
static double rss(){QFile f("/proc/self/status");f.open(QIODevice::ReadOnly);for(auto l:f.readAll().split('\n'))if(l.startsWith("VmHWM"))return l.simplified().split(' ')[1].toDouble()/1024;return 0;}
#define WAIT(c,ms) do{QElapsedTimer t;t.start();while(!(c)&&t.elapsed()<ms)QTest::qWait(20);if(!(c)){printf("TIMEOUT line %d: %s\n",__LINE__,#c);return 1;}}while(0)
int main(int n,char** v){
  QApplication app(n,v);QCoreApplication::setOrganizationName("P1Trial");QCoreApplication::setApplicationName("flow");
  const QString dir=v[1],shots=v[3],tag=v[4];const QPointF a(atof(v[5]),atof(v[6])),b(atof(v[7]),atof(v[8]));QDir().mkpath(shots);
  app::ImportResult entry;for(const auto& f:QDir(dir).entryInfoList({"*.sqlite"},QDir::Files))entry=data::ImportedDataset(f.absoluteFilePath()).summary();
  {ui::TilePyramid t(nullptr,QDir(dir).filePath("map-pyramids"));const auto d=t.cacheDirectory(entry)+"/xyz-v4-labels2";QDir().mkpath(d);if(!QFile::exists(d+"/geometry.sqlite"))QFile::copy(v[2],d+"/geometry.sqlite");}
  ui::Theme theme;theme.apply(app);QElapsedTimer boot;boot.start();app::MainWindow w(theme,nullptr,dir);w.resize(1280,850);w.setCurrentPage("map");w.show();const double startup=boot.nsecsElapsed()/1e6;
  auto* canvas=w.findChild<QWidget*>("mapRenderCanvas");auto* flow=w.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
  printf("%s gpu available=%d active=%d renderer=%s startup=%.0f ms\n",v[4],canvas->property("gpuAvailable").toBool(),canvas->property("gpuActive").toBool(),qPrintable(canvas->property("gpuRenderer").toString()),startup);
  flow->loadNearRoads(entry,{a},2.);WAIT(done.count()>=1,20000);flow->setEndpoint(true,a);flow->setEndpoint(false,b);
  auto* go=w.findChild<QPushButton*>("startMapNavigation");WAIT(go->isVisible()&&go->isEnabled(),20000);
  QTest::mouseClick(go,Qt::LeftButton);WAIT(canvas->property("navigationActive").toBool(),30000);
  auto* drive=w.findChild<ui::SimulatedDrive*>("simulatedDrive");if(auto* s=w.findChild<QComboBox*>("navigationSpeed"))s->setCurrentIndex(s->count()-1);
  QTest::qWait(4000);{const auto r=flow->state().route;drive->beginDrag();drive->dragTo(r[r.size()/2]);drive->endDrag();}QTest::qWait(9000);WAIT(canvas->property("tilesComplete").toBool(),10000);canvas->grab().save(shots+"/"+tag+"-nav.png");
  printf("route points %d, driven %d reroutes, paint %.2f ms render %.2f ms\n",int(flow->state().route.size()),drive->rerouteCount(),canvas->property("gpuPaintMs").toDouble(),canvas->property("renderElapsedMs").toDouble());
  if(auto* p=w.findChild<QPushButton*>("navigationPause"))p->click();
  // Pan by dragging: time from input to the picture being on the widget.
  std::vector<double> pan;QPoint at(900,500);QTest::mousePress(canvas,Qt::LeftButton,{},at);
  for(int i=0;i<60;++i){at-=QPoint(6,0);QElapsedTimer t;t.start();QTest::mouseMove(canvas,at);auto* gl=canvas->findChild<QWidget*>("mapGlLayer");if(gl&&gl->isVisible())gl->repaint();else canvas->repaint();pan.push_back(t.nsecsElapsed()/1e6);QTest::qWait(5);}
  QTest::mouseRelease(canvas,Qt::LeftButton,{},at);
  printf("pan P50/P95 %.2f/%.2f ms, VmHWM %.0f MiB\n",q(pan,.5),q(pan,.95),rss());
  if(auto* f=w.findChild<QAction*>("fitNavigationResult"))f->trigger();QTest::qWait(1500);WAIT(canvas->property("tilesComplete").toBool(),20000);QTest::qWait(300);canvas->grab().save(shots+"/"+tag+"-fit.png");
  if(auto* g=w.findChild<QAction*>("mapGpuRendering");g&&g->isEnabled())for(int i=0;i<6;++i){g->trigger();QTest::qWait(150);}
  drive->stop();theme.setDark(true);QTest::qWait(2500);canvas->grab().save(shots+"/"+tag+"-dark.png");printf("ok\n");return 0;}
