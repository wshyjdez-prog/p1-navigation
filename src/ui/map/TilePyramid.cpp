#include "TilePyramid.h"
#include "LocalTiles.h"
#include "MapFrame.h"
#include "ui/common/MapColors.h"
#include <QtConcurrent>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QStandardPaths>
#include <QTimer>
#include <QLineF>
#include <QElapsedTimer>
#include <QSet>
#include <QThread>
#include <QThreadPool>
#include <cmath>
#include <algorithm>
#include <exception>
#include <mutex>
#ifdef __GLIBC__
#include <malloc.h>
#endif

namespace p1::ui {
namespace {
constexpr double world=kTileWorldMetres;
constexpr int pixels=kTilePixels, minimumZoom=kMinTileZoom,maximumZoom=kMaxTileZoom;
constexpr int kOverscanPixels=TilePyramid::kOverscan;constexpr qint64 kProgressiveMs=100;
void check(const std::shared_ptr<std::atomic_bool>& c){if(c->load())throw std::runtime_error("已取消");}
QPoint tileAt(QPointF p,int z){double n=std::ldexp(1.,z);return {std::clamp(int(std::floor((p.x()/world+.5)*n)),0,int(n)-1),std::clamp(int(std::floor((.5-p.y()/world)*n)),0,int(n)-1)};}
}
QPointF mapProject(QPointF g){const double lat=std::clamp(g.y(),-85.05112878,85.05112878);return {g.x()/360.*world,std::log(std::tan(std::acos(-1.)/4+lat*std::acos(-1.)/360))*world/(2*std::acos(-1.))};}
QPointF mapUnproject(QPointF p){return {p.x()/world*360,(2*std::atan(std::exp(p.y()/world*2*std::acos(-1.)))-std::acos(-1.)/2)*180/std::acos(-1.)};}

// Composes the tiles of one source into frames. Used by one worker at a time; tiles are
// loaded on tilePool.
class TileBackend {
public:
    const std::shared_ptr<TileSource> source;
    // Set when this map is closed. The index build only stops for that: a view that
    // keeps moving (navigation) would otherwise cancel it again and again.
    const std::shared_ptr<std::atomic_bool> closed=std::make_shared<std::atomic_bool>(false);
    QThreadPool tilePool;
    QImage lastFrame;QRectF lastView;bool lastDark=false,lastNames=true;
    bool ready=false;QVector<TileId> warm;int nextWarm=0;
    explicit TileBackend(std::shared_ptr<TileSource> s):source(std::move(s)) {tilePool.setMaxThreadCount(source->parallelLoads());}
    void ensure() {if(ready)return;source->prepare(closed);warm=source->warmUp();ready=true;}
    // Edge loading (DEC-20261111-1-edge-loading-01): the frame extends
    // kOverscanPixels beyond every edge so a pan shows prepared content; a
    // coarse level (z-2) is generated first for uncovered tiles; missing tiles
    // are generated centre-first and the frame is republished in batches.
    void frame(QRectF requested,QSize requestedSize,bool dark,bool names,const std::shared_ptr<std::atomic_bool>& token,const std::function<void(QImage,QRectF,PyramidStats)>& publish,const std::function<void(QVector<SceneLabel>)>& publishLabels) {
        ensure();check(token);const auto& tiles=source;const auto keeps=[&]{return lastDark==dark&&lastNames==names;};
        // The level and its tile budget follow the visible view only.
        int z=std::clamp(int(std::floor(std::log2(world*requestedSize.width()/requested.width()/pixels))),minimumZoom,maximumZoom);
        QPoint a,c;do{a=tileAt({requested.left(),requested.bottom()},z);c=tileAt({requested.right(),requested.top()},z);if((c.x()-a.x()+1)*(c.y()-a.y()+1)<=128||z==minimumZoom)break;--z;}while(true);
        const double sx=requested.width()/requestedSize.width(),sy=requested.height()/requestedSize.height();
        const QRectF view=requested.adjusted(-kOverscanPixels*sx,-kOverscanPixels*sy,kOverscanPixels*sx,kOverscanPixels*sy);
        const QSize size=requestedSize+QSize(2*kOverscanPixels,2*kOverscanPixels);
        a=tileAt({view.left(),view.bottom()},z);c=tileAt({view.right(),view.top()},z);
        QVector<QPoint> missing;
        auto compose=[&](bool complete=false){
            QImage out=reprojectMapFrame(keeps()?lastFrame:QImage(),lastView,view,size,mapColors(dark).land);
            const QRectF retained=keeps()&&!lastFrame.isNull()?mapFrameTargetRect(lastView,view,size):QRectF();
            QPainter p(&out);p.setRenderHint(QPainter::SmoothPixmapTransform);PyramidStats stats;stats.zoom=z;stats.complete=complete;missing.clear();
            const QRectF visible((requested.left()-view.left())/view.width()*size.width(),(view.bottom()-requested.bottom())/view.height()*size.height(),requestedSize.width(),requestedSize.height());
            stats.roads=tiles->roadCount(requested);
            for(int y=a.y();y<=c.y();++y)for(int x=a.x();x<=c.x();++x){check(token);auto image=tiles->cached({z,x,y,dark,names});const bool hit=!image.isNull();bool parentImage=false;QRectF source;
                if(!hit)missing.append({x,y});
                if(image.isNull())for(int parent=z-1;parent>=minimumZoom;--parent){int factor=1<<(z-parent);image=tiles->cached({parent,x/factor,y/factor,dark,names});if(!image.isNull()){source=QRectF((x%factor)*double(image.width())/factor,(y%factor)*double(image.width())/factor,double(image.width())/factor,double(image.width())/factor);parentImage=true;++stats.parents;break;}}
                const auto r=tileRect(z,x,y);QRectF target((r.left()-view.left())/view.width()*size.width(),(view.bottom()-r.bottom())/view.height()*size.height(),r.width()/view.width()*size.width(),r.height()/view.height()*size.height());
                if(!image.isNull()) {
                    if(!parentImage)source=QRectF(QPointF(),image.size());
                    p.save();
                    // A coarse placeholder must never erase retained detail.
                    if(parentImage&&retained.isValid()) {
                        QPainterPath clip;clip.addRect(target);const auto overlap=target.intersected(retained);
                        if(!overlap.isEmpty())clip.addRect(overlap);
                        p.setClipPath(clip);
                    }
                    p.drawImage(target,image,source);p.restore();
                } else if(!(retained.isValid()&&retained.contains(target))&&target.intersects(visible))++stats.blank;
                ++stats.tiles;if(hit)++stats.hits;
            }p.end();lastFrame=out;lastView=view;lastDark=dark;lastNames=names;publish(out,view,stats);};
        compose();
        if(!names)publishLabels(source->sceneLabels(view,z+1,token));
        // Centre-first: the visible middle fills before the margins.
        const QPointF centre=requested.center();
        auto byDistance=[&](QVector<QPoint>& tiles,int level){std::sort(tiles.begin(),tiles.end(),[&](QPoint l,QPoint r){return QLineF(tileRect(level,l.x(),l.y()).center(),centre).length()<QLineF(tileRect(level,r.x(),r.y()).center(),centre).length();});};
                auto generateAll=[&](QVector<QPoint> wanted,int level){byDistance(wanted,level);
            // Workers take the tiles in order; this thread keeps publishing what is ready.
            std::exception_ptr failure;std::mutex failureLock;std::atomic_bool stop{false};
            for(auto t:wanted)tilePool.start([&,t]{
                if(stop.load())return;
                try{check(token);source->load({level,t.x(),t.y(),dark,names},token);}
                catch(...){stop.store(true);const std::lock_guard lock(failureLock);if(!failure)failure=std::current_exception();}});
            // Captured locals live until every worker is done, also when compose() throws.
            try{while(!tilePool.waitForDone(int(kProgressiveMs)))compose();}
            catch(...){stop.store(true);tilePool.waitForDone();throw;}
            if(failure)std::rethrow_exception(failure);
            };
        if(z>=2&&!missing.isEmpty()){
            QSet<quint64> seen;QVector<QPoint> coarse;
            for(auto t:missing){const QPoint q(t.x()>>2,t.y()>>2);const quint64 k=(quint64(quint32(q.x()))<<32)|quint32(q.y());if(!seen.contains(k)){seen.insert(k);coarse.append(q);}}
            generateAll(coarse,z-2);compose();
        }
        if(!missing.isEmpty())generateAll(missing,z);
        compose(true);
        source->trim();
    }
};

double clarityDensity(MapClarity c){return c==MapClarity::High?2.:c==MapClarity::Medium?1.5:1.;}
TilePyramid::TilePyramid(QObject* p,QString root):QObject(p),root_(std::move(root)){pool_.setMaxThreadCount(1);if(root_.isEmpty())root_=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/map-pyramids";}
TilePyramid::~TilePyramid(){if(backend_)backend_->closed->store(true);if(cancel_)cancel_->store(true);pool_.waitForDone();}
void TilePyramid::setDataset(const app::ImportResult& e,std::shared_ptr<const data::OsmxDataset> ds){
    setSource([e,ds=std::move(ds)](const QString& root,double density){return openLocalTiles(e,ds,root,density);});
}
void TilePyramid::setSource(SourceFactory open){
    if(backend_)backend_->closed->store(true);
    ++generation_;if(cancel_)cancel_->store(true);pending_=false;open_=std::move(open);
    backend_=std::make_shared<TileBackend>(open_(root_,clarityDensity(clarity_)));
}
void TilePyramid::clearDataset(){if(backend_)backend_->closed->store(true);++generation_;if(cancel_)cancel_->store(true);pending_=false;open_={};backend_.reset();view_={};}
QString TilePyramid::cacheDirectory(const app::ImportResult& e)const{return tileCacheDirectory(e,root_);}
void TilePyramid::discardCache(const QString& directory){
    // Only a namespace directly below the cache root may be removed.
    if(directory.isEmpty()||QFileInfo(directory).absolutePath()!=QDir(root_).absolutePath())return;
    // One worker thread: this runs after a frame that may still write tiles there.
    pool_.start([directory]{QDir(directory).removeRecursively();});
}
void TilePyramid::setClarity(MapClarity c){
    if(c==clarity_)return;
    clarity_=c;
    if(!open_)return;
    // A fresh backend keeps worker-owned state (memory cache, retained frame) single-threaded.
    backend_->closed->store(true);++generation_;if(cancel_)cancel_->store(true);backend_=std::make_shared<TileBackend>(open_(root_,clarityDensity(c)));
    if(view_.isValid()&&!size_.isEmpty()){pending_=true;if(!watcher_)start();}
}
void TilePyramid::request(QRectF v,QSize size,bool dark,bool names){if(!backend_||!v.isValid()||size.isEmpty())return;view_=v;size_=size;dark_=dark;names_=names;++generation_;if(cancel_)cancel_->store(true);pending_=true;if(!watcher_)start();}
void TilePyramid::start(){
    pending_=false;const auto backend=backend_;const auto generation=generation_;const auto view=view_;const auto size=size_;const bool dark=dark_,names=names_;
    auto token=std::make_shared<std::atomic_bool>(false);cancel_=token;auto* watcher=new QFutureWatcher<QString>(this);watcher_=watcher;emit statusChanged(preparingText());
    connect(watcher,&QFutureWatcher<QString>::finished,this,[this,watcher,generation]{auto error=watcher->result();watcher_=nullptr;watcher->deleteLater();if(generation==generation_)emit statusChanged(error);
        // A network source tries again by itself while the same view is wanted.
        if(!error.isEmpty()&&generation==generation_&&backend_&&backend_->source->retryMs()>0)
            QTimer::singleShot(backend_->source->retryMs(),this,[this,generation]{if(generation==generation_&&!watcher_&&backend_&&view_.isValid())start();});
        if(pending_)start();});
    watcher->setFuture(QtConcurrent::run(&pool_,[this,backend,generation,view,size,dark,names,token]{try{
        backend->frame(view,size,dark,names,token,[this,generation,token](QImage image,QRectF frameView,PyramidStats stats){QMetaObject::invokeMethod(this,[this,generation,frameView,image,stats,token]{if(generation==generation_&&!token->load())emit frameReady(image,frameView,stats);},Qt::QueuedConnection);},
            [this,generation,token](QVector<SceneLabel> labels){QMetaObject::invokeMethod(this,[this,generation,labels,token]{if(generation==generation_&&!token->load())emit labelsReady(labels);},Qt::QueuedConnection);});
        // Visible work has priority. Idle pre-generation yields after each tile.
        const bool warming=backend->nextWarm<backend->warm.size();
        while(backend->nextWarm<backend->warm.size()){check(token);const auto w=backend->warm[backend->nextWarm];backend->source->load(w,token);++backend->nextWarm;}
#ifdef __GLIBC__
        // Drawing whole provinces needs hundreds of MB for a moment; glibc would keep them.
        if(warming)malloc_trim(0);
#endif
        backend->source->trim();return QString();
    }catch(const std::exception& e){return token->load()?QString():QString::fromUtf8(e.what());}}));
}
}
