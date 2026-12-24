// Local renderer on the real Wuhan index. Usage: CACHE_SQLITE GEOMETRY ROOT RUNS SHOTDIR
#include "ui/map/TilePyramid.h"
#include "ui/map/MapFrame.h"
#include "ui/common/Theme.h"
#include "contracts/ImportedDataset.h"
#include "pal/linux/renderer/LinuxRenderer.h"
#include <QApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QPainter>
#include <QTimer>
#include <QFile>
#include <algorithm>
#include <cmath>
#include <cstdio>
using namespace p1;
constexpr double world=40075016.68557849;
static double q(std::vector<double> v,double p){if(v.empty())return -1;std::sort(v.begin(),v.end());return v[std::min(v.size()-1,size_t(std::ceil(p*v.size()))-1)];}
int main(int argc,char** argv){
  QApplication app(argc,argv);const auto entry=data::ImportedDataset(QString(argv[1])).summary();const QString root=argv[3];const int runs=atoi(argv[4]);const QString shots=argv[5];const bool clarity=argc>6;
  {ui::TilePyramid t(nullptr,root);const auto d=t.cacheDirectory(entry)+"/xyz-v4-labels2";QDir().mkpath(d);if(!QFile::exists(d+"/geometry.sqlite"))QFile::copy(argv[2],d+"/geometry.sqlite");}
  const QSize size(1280,800);const QPointF centres[]={{114.305,30.593},{114.40,30.505},{114.27,30.61}};const char* names[]={"wuchang","guanggu","hankou"};
  for(double z:{13.415,15.415,17.415}){std::vector<double> first,cold,warm,pan,edge,over;
   for(int run=0;run<runs;++run)for(int c=0;c<3;++c){
    {QDirIterator it(root,{"raster-style*"},QDir::Dirs,QDirIterator::Subdirectories);QStringList l;while(it.hasNext())l<<it.next();for(auto&x:l)QDir(x).removeRecursively();}
    ui::TilePyramid p(nullptr,root);p.setDataset(entry,{});if(clarity)p.setClarity(ui::MapClarity::High);
    const auto m=ui::mapProject(centres[c]);const double w=world*size.width()/(256*std::pow(2.,z)),h=w*size.height()/size.width();QRectF view(m.x()-w/2,m.y()-h/2,w,h);
    QImage frame;QRectF fv;
    auto once=[&](QRectF v,double* f){QEventLoop loop;QElapsedTimer t;double done=-1;auto con=QObject::connect(&p,&ui::TilePyramid::frameReady,&loop,[&](QImage im,QRectF r,ui::PyramidStats st){if(f&&*f<0&&st.blank==0)*f=t.nsecsElapsed()/1e6;if(st.complete){done=t.nsecsElapsed()/1e6;frame=im;fv=r;loop.quit();}});t.start();p.request(v,size,false);QTimer::singleShot(60000,&loop,&QEventLoop::quit);loop.exec();QObject::disconnect(con);return done;};
    double f=-1;cold.push_back(once(view,&f));first.push_back(f);warm.push_back(once(view,nullptr));
    if(run==0){QDir().mkpath(shots);ui::reprojectMapFrame(frame,fv,view,size,Qt::magenta).save(QString("%1/%2-%3.png").arg(shots,names[c]).arg(int(z)));}
    // What MapCanvas::paintEvent does on every pan event: draw the retained frame at its new place.
    QImage screen(size,QImage::Format_ARGB32_Premultiplied);
    for(int i=0;i<60;++i){QRectF v=view.translated(w*i/400.,0);QElapsedTimer t;t.start();QPainter g(&screen);g.setRenderHint(QPainter::SmoothPixmapTransform);g.fillRect(screen.rect(),Qt::white);g.drawImage(ui::mapFrameTargetRect(fv,v,size),frame);g.end();pan.push_back(t.nsecsElapsed()/1e6);}
    // Jump one full screen sideways: time until the new area is complete.
    edge.push_back(once(view.translated(w,0),nullptr));
    // Route, vehicle and guidance over a cached base (one navigation tick).
    renderer::MapScene s;s.logicalSize=size;s.dataVersion="t";s.source=renderer::MapSource::Real;s.tiles.append({"b",QRectF(QPointF(),size),ui::reprojectMapFrame(frame,fv,view,size,Qt::white),0,"t",renderer::MapSource::Real});
    renderer::RouteLine r;r.id="astar";r.dataVersion="t";r.width=6;for(int i=0;i<400;++i)r.points.append({i*3.2,400+120*std::sin(i/40.)});s.routes.append(r);
    s.markers.append({"v",{640,400},renderer::MarkerKind::CurrentPosition,QColor("#6F42D8"),{},11,30,90});
    contracts::NavigationSnapshot nav;QImage cb;QString ck;for(int i=0;i<20;++i){auto out=renderer::LinuxRenderer::render(s,&nav,size,renderer::RenderMode::CachedBase,i,cb,ck);cb=out.baseCache;ck=out.baseCacheKey;if(i>2)over.push_back(out.stats.elapsedUs/1e3);}
   }
   std::printf("z%.3f n=%zu | first-filled %.0f/%.0f | cold-complete %.0f/%.0f | warm %.1f/%.1f | next-screen %.0f/%.0f | pan-paint %.2f/%.2f | nav-overlay %.2f/%.2f (P50/P95 ms)\n",z,cold.size(),q(first,.5),q(first,.95),q(cold,.5),q(cold,.95),q(warm,.5),q(warm,.95),q(edge,.5),q(edge,.95),q(pan,.5),q(pan,.95),q(over,.5),q(over,.95));std::fflush(stdout);
  }
  QFile st("/proc/self/status");if(st.open(QIODevice::ReadOnly))for(auto l:st.readAll().split('\n'))if(l.startsWith("VmHWM"))std::printf("%s\n",l.constData());
}
