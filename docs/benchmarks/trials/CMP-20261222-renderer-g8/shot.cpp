// shot CACHE_SQLITE ROOT OUTDIR NAME:LON:LAT:Z[:d] ... ; Z = level of the 256 px tiles
#include "ui/map/TilePyramid.h"
#include "ui/map/MapFrame.h"
#include "contracts/ImportedDataset.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <cmath>
#include <cstdio>
using namespace p1;
int main(int argc,char** argv){QApplication app(argc,argv);const auto entry=data::ImportedDataset(QString(argv[1])).summary();QDir().mkpath(argv[3]);
 for(int i=4;i<argc;++i){const auto f=QString(argv[i]).split(':');const double z=f[3].toDouble();const QSize size(900,620);
  ui::TilePyramid p(nullptr,argv[2]);p.setDataset(entry,{});const auto m=ui::mapProject({f[1].toDouble(),f[2].toDouble()});const double w=40075016.68557849*size.width()/(256*std::pow(2.,z)),h=w*size.height()/size.width();const QRectF view(m.x()-w/2,m.y()-h/2,w,h);
  QEventLoop loop;QElapsedTimer t;t.start();QImage frame;QRectF fv;QObject::connect(&p,&ui::TilePyramid::frameReady,&loop,[&](QImage im,QRectF r,ui::PyramidStats st){if(st.complete){frame=im;fv=r;loop.quit();}});p.request(view,size,f.size()>4);loop.exec();
  ui::reprojectMapFrame(frame,fv,view,size,Qt::magenta).save(QString("%1/%2.png").arg(argv[3],f[0]));std::printf("%s z%.1f %lld ms\n",qPrintable(f[0]),z,(long long)t.elapsed());std::fflush(stdout);}
}
