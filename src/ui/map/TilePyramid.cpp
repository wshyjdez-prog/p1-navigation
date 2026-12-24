#include "TilePyramid.h"
#include "AreaLabels.h"
#include "MapFrame.h"
#include "RoadStyle.h"
#include "ui/common/Theme.h"
#include "pal/linux/renderer/RoadPainter.h"
#include "data/import/Sqlite.h"
#include <QtConcurrent>
#include <QCache>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDirIterator>
#include <QFileInfo>
#include <QLockFile>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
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

namespace p1::ui {
namespace {
constexpr double world=40075016.68557849;
constexpr int pixels=256, minimumZoom=0,maximumZoom=18;
constexpr int kOverscanPixels=TilePyramid::kOverscan;constexpr qint64 kProgressiveMs=100;
// Tiles are independent, so several are rasterised at once. Half the cores, at
// most four: the UI, matching and routing keep the rest.
int tileThreads(){return std::clamp(QThread::idealThreadCount()/2,1,4);}
constexpr qint64 diskLimit=2LL*1024*1024*1024;
void check(const std::shared_ptr<std::atomic_bool>& c){if(c->load())throw std::runtime_error("已取消");}
QString hash(const QByteArray& data){return QString::fromLatin1(QCryptographicHash::hash(data,QCryptographicHash::Sha256).toHex());}
QRectF tileRect(int z,int x,int y){double step=world/std::ldexp(1.,z);return {-world/2+x*step,world/2-(y+1)*step,step,step};}
QPoint tileAt(QPointF p,int z){double n=std::ldexp(1.,z);return {std::clamp(int(std::floor((p.x()/world+.5)*n)),0,int(n)-1),std::clamp(int(std::floor((.5-p.y()/world)*n)),0,int(n)-1)};}
}
QPointF mapProject(QPointF g){const double lat=std::clamp(g.y(),-85.05112878,85.05112878);return {g.x()/360.*world,std::log(std::tan(std::acos(-1.)/4+lat*std::acos(-1.)/360))*world/(2*std::acos(-1.))};}
QPointF mapUnproject(QPointF p){return {p.x()/world*360,(2*std::atan(std::exp(p.y()/world*2*std::acos(-1.)))-std::acos(-1.)/2)*180/std::acos(-1.)};}

namespace {
QString datasetCacheDirectory(const app::ImportResult& entry,const QString& root) {
    const auto identity=entry.sourceSha256+"/"+entry.datasetId+"/"+entry.cachePath+"/"+QString::number(QFileInfo(entry.cachePath).lastModified().toMSecsSinceEpoch());
    return QDir(root).filePath(hash(identity.toUtf8()));
}
}
class TileBackend {
public:
    app::ImportResult entry;std::shared_ptr<const data::OsmxDataset> roads;double density=1;
    int out()const{return qRound(pixels*density);}
    QString directory;bool ready=false;
    // Set when this map is closed. The index build only stops for that: a view that
    // keeps moving (navigation) would otherwise cancel it again and again.
    const std::shared_ptr<std::atomic_bool> closed=std::make_shared<std::atomic_bool>(false);
    // Shared by the frame worker and the tile workers; guarded by cacheLock.
    std::mutex cacheLock;QCache<QString,QImage> memory{128*1024};
    std::mutex pathLock;QHash<qint64,QVector<QPointF>> labelPaths; // road geometry of a label
    QThreadPool tilePool;
    QImage lastFrame;QRectF lastView;bool lastDark=false,lastNames=true;
    struct Warm {int z,x,y;bool dark;};QVector<Warm> warm;int nextWarm=0;
    TileBackend(app::ImportResult e,std::shared_ptr<const data::OsmxDataset> ds,QString root,double d):entry(std::move(e)),roads(std::move(ds)),density(d) {
        tilePool.setMaxThreadCount(tileThreads());
        // Versioned namespaces isolate dataset, coordinate scheme and styles.
        directory=datasetCacheDirectory(entry,root)+"/xyz-v6-rail";
    }
    void ensure() {
        if(ready)return;
        const auto& token=closed;
        check(token);
        if(!QDir().mkpath(directory))throw std::runtime_error("无法创建地图缓存目录，请检查目录权限和磁盘空间");
        QLockFile lock(directory+"/build.lock");
        while(!lock.tryLock(100)){check(token);if(lock.error()!=QLockFile::LockFailedError)throw std::runtime_error("无法锁定地图索引缓存，请检查目录权限");}
        const QString path=directory+"/geometry.sqlite";
        if(QFileInfo::exists(path)) {
            try{data::detail::Db db(path,true);data::detail::Statement s(db,"SELECT value FROM metadata WHERE key='complete'");if(s.row()&&s.text(0)=="1")ready=true;}catch(const std::exception&){}
        }
        if(!ready){
            const QString temporary=directory+"/geometry.build.sqlite";QFile::remove(temporary);
            try{
                {data::detail::Db db(temporary);db.exec("PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; BEGIN; CREATE TABLE metadata(key TEXT PRIMARY KEY,value TEXT); CREATE TABLE roads(id INTEGER PRIMARY KEY,z INTEGER,name TEXT,geometry BLOB,link INTEGER); CREATE VIRTUAL TABLE bounds USING rtree(id,minx,maxx,miny,maxy);");
                data::detail::Statement insert(db,"INSERT INTO roads VALUES(?,?,?,?,?)"),bounds(db,"INSERT INTO bounds VALUES(?,?,?,?,?)");qint64 id=0;
                AreaLabelWriter labelWriter(db);
                data::visitMapRoads(entry,roads,[&](const data::MapRoad& r){check(token);QByteArray bytes;QDataStream stream(&bytes,QIODevice::WriteOnly);stream.setVersion(QDataStream::Qt_6_4);QRectF box;bool first=true;
                    QVector<QPointF> points;points.reserve(r.points.size());for(auto geo:r.points){const auto p=mapProject(geo);points.append(p);if(first){box=QRectF(p,QSizeF(0,0));first=false;}else{box=QRectF(QPointF(std::min(box.left(),p.x()),std::min(box.top(),p.y())),QPointF(std::max(box.right(),p.x()),std::max(box.bottom(),p.y())));}}
                    stream<<points;insert.integer(1,++id);insert.integer(2,r.minZoom);insert.text(3,r.name);insert.integer(5,r.link);
                    data::detail::error(db.value,sqlite3_bind_blob(insert.value,4,bytes.constData(),int(bytes.size()),SQLITE_TRANSIENT));insert.insert();
                    bounds.integer(1,id);bounds.real(2,box.left());bounds.real(3,box.right());bounds.real(4,box.top());bounds.real(5,box.bottom());bounds.insert();
                    if(auto label=makeRoadLabel(r.minZoom,r.name,points))labelWriter.add(*label);
                },token);
                db.exec("CREATE TABLE rails(id INTEGER PRIMARY KEY,z INTEGER,kind INTEGER,service INTEGER,bridge INTEGER,tunnel INTEGER,geometry BLOB); CREATE VIRTUAL TABLE rail_bounds USING rtree(id,minx,maxx,miny,maxy);");
                data::detail::Statement railInsert(db,"INSERT INTO rails VALUES(?,?,?,?,?,?,?)"),railBounds(db,"INSERT INTO rail_bounds VALUES(?,?,?,?,?)");qint64 railId=0;
                data::visitMapRails(entry,roads,[&](const data::MapRail& r){check(token);QVector<QPointF> points;points.reserve(r.points.size());double minx=1e100,miny=1e100,maxx=-1e100,maxy=-1e100;
                    for(auto geo:r.points){const auto p=mapProject(geo);points.append(p);minx=std::min(minx,p.x());maxx=std::max(maxx,p.x());miny=std::min(miny,p.y());maxy=std::max(maxy,p.y());}
                    QByteArray bytes;QDataStream stream(&bytes,QIODevice::WriteOnly);stream.setVersion(QDataStream::Qt_6_4);stream<<points;
                    railInsert.integer(1,++railId);railInsert.integer(2,r.minZoom);railInsert.integer(3,int(r.kind));railInsert.integer(4,r.service);railInsert.integer(5,r.bridge);railInsert.integer(6,r.tunnel);
                    data::detail::error(db.value,sqlite3_bind_blob(railInsert.value,7,bytes.constData(),int(bytes.size()),SQLITE_TRANSIENT));railInsert.insert();
                    railBounds.integer(1,railId);railBounds.real(2,minx);railBounds.real(3,maxx);railBounds.real(4,miny);railBounds.real(5,maxy);railBounds.insert();
                },token);
                db.exec("CREATE TABLE areas(id INTEGER PRIMARY KEY,kind INTEGER,z INTEGER,geometry BLOB); CREATE VIRTUAL TABLE area_bounds USING rtree(id,minx,maxx,miny,maxy);");
                data::detail::Statement areaInsert(db,"INSERT INTO areas VALUES(?,?,?,?)"),areaBounds(db,"INSERT INTO area_bounds VALUES(?,?,?,?,?)");qint64 areaId=0;
                const auto areaStats=data::visitMapAreas(entry,roads,[&](const data::MapArea& a){
                    check(token);QVector<QPointF> outer;QVector<QVector<QPointF>> holes;double minx=1e100,miny=1e100,maxx=-1e100,maxy=-1e100;
                    for(auto geo:a.outer){auto p=mapProject(geo);outer.append(p);minx=std::min(minx,p.x());maxx=std::max(maxx,p.x());miny=std::min(miny,p.y());maxy=std::max(maxy,p.y());}
                    for(const auto& ring:a.holes){QVector<QPointF> h;for(auto geo:ring)h.append(mapProject(geo));holes.append(std::move(h));}
                    QByteArray bytes;QDataStream stream(&bytes,QIODevice::WriteOnly);stream.setVersion(QDataStream::Qt_6_4);stream<<outer<<holes;
                    areaInsert.integer(1,++areaId);areaInsert.integer(2,int(a.kind));areaInsert.integer(3,a.minZoom);
                    data::detail::error(db.value,sqlite3_bind_blob(areaInsert.value,4,bytes.constData(),int(bytes.size()),SQLITE_TRANSIENT));areaInsert.insert();
                    areaBounds.integer(1,areaId);areaBounds.real(2,minx);areaBounds.real(3,maxx);areaBounds.real(4,miny);areaBounds.real(5,maxy);areaBounds.insert();
                    if(auto label=makeAreaLabel(a.kind,a.minZoom,a.name,outer,holes))labelWriter.add(*label);
                },token);
                data::detail::Statement meta(db,"INSERT INTO metadata VALUES(?,?)");meta.text(1,"areas");meta.text(2,QString::number(areaStats.emitted));meta.insert();meta.text(1,"skipped_areas");meta.text(2,QString::number(areaStats.skipped));meta.insert();meta.text(1,"map_labels");meta.text(2,QString::number(labelWriter.count()));meta.insert();
                db.exec("INSERT INTO metadata VALUES('complete','1'); COMMIT;");}
                check(token);QFile::remove(path);if(!QFile::rename(temporary,path))throw std::runtime_error("无法发布地图金字塔索引");
            }catch(...){QFile::remove(temporary);throw;}
            ready=true;
        }
        // Entire imported coverage, bounded work: low levels first. Large
        // extracts retain lazy tiles beyond the explicit warm-up budget.
        const auto b=entry.hasBounds?data::OsmxBounds{entry.minLat,entry.minLon,entry.maxLat,entry.maxLon,true}:(roads?roads->bounds():data::OsmxBounds{});
        if(b.valid)for(int z=8;z<=10;++z){auto a=tileAt(mapProject({b.minLon,b.maxLat}),z),c=tileAt(mapProject({b.maxLon,b.minLat}),z);
            for(int y=a.y();y<=c.y()&&warm.size()<4096;++y)for(int x=a.x();x<=c.x()&&warm.size()<4096;++x){warm.append({z,x,y,false});warm.append({z,x,y,true});}}
    }
    // Raster style changes do not invalidate the expensive geometry index.
    QString key(int z,int x,int y,bool dark,bool names)const{return QString("raster-style10%6-d%5/%1/%2/%3/%4.png").arg(dark?"dark":"light").arg(z).arg(x).arg(y).arg(out()).arg(names?"":"-plain");}
    void remember(const QString& k,const QImage& image){const std::lock_guard lock(cacheLock);memory.insert(k,new QImage(image),int(image.sizeInBytes()/1024));}
    QImage cached(int z,int x,int y,bool dark,bool names) {
        auto k=key(z,x,y,dark,names);{const std::lock_guard lock(cacheLock);if(auto* image=memory.object(k))return *image;}
        const auto path=directory+"/"+k;QImage image(path);
        if(image.size()!=QSize(out(),out()))return {};
        remember(k,image);
        QFile file(path);if(file.open(QIODevice::ReadOnly))file.setFileTime(QDateTime::currentDateTimeUtc(),QFileDevice::FileModificationTime);
        return image;
    }
    QImage generate(int z,int x,int y,bool dark,bool names,const std::shared_ptr<std::atomic_bool>& token,int* roadCount=nullptr) {
        check(token);auto image=cached(z,x,y,dark,names);if(!image.isNull())return image;
        const auto rect=tileRect(z,x,y);const double margin=rect.width()*16/pixels;auto query=rect.adjusted(-margin,-margin,margin,margin);
        data::detail::Db db(directory+"/geometry.sqlite",true);
        sqlite3_progress_handler(db.value,1000,[](void* p){return static_cast<std::atomic_bool*>(p)->load()?1:0;},token.get());
        data::detail::Statement s(db,"SELECT r.z,r.name,r.geometry,r.link FROM bounds b JOIN roads r ON r.id=b.id WHERE b.minx<=? AND b.maxx>=? AND b.miny<=? AND b.maxy>=? AND r.z<=? ORDER BY r.z DESC,r.id");
        s.real(1,query.right());s.real(2,query.left());s.real(3,query.bottom());s.real(4,query.top());s.integer(5,z);
        image=QImage(out(),out(),QImage::Format_ARGB32_Premultiplied);auto colors=mapColors(dark);image.fill(colors.land);QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
        // All drawing stays in the logical 256 px tile space.
        painter.scale(density,density);
        data::detail::Statement areas(db,"SELECT a.kind,a.geometry FROM area_bounds b JOIN areas a ON a.id=b.id WHERE b.minx<=? AND b.maxx>=? AND b.miny<=? AND b.maxy>=? AND a.z<=? ORDER BY a.kind,(b.maxx-b.minx)*(b.maxy-b.miny) DESC,a.id");
        areas.real(1,query.right());areas.real(2,query.left());areas.real(3,query.bottom());areas.real(4,query.top());areas.integer(5,z);
        while(areas.row()){
            check(token);auto* data=static_cast<const char*>(sqlite3_column_blob(areas.value,1));QByteArray bytes(data,sqlite3_column_bytes(areas.value,1));QDataStream stream(bytes);stream.setVersion(QDataStream::Qt_6_4);
            QVector<QPointF> outer;QVector<QVector<QPointF>> holes;stream>>outer>>holes;if(stream.status()!=QDataStream::Ok||outer.size()<4)throw std::runtime_error("面要素缓存损坏");
            QPainterPath path;path.setFillRule(Qt::OddEvenFill);auto ring=[&](const QVector<QPointF>& points){if(points.isEmpty())return;auto pixel=[&](QPointF p){return QPointF((p.x()-rect.left())/rect.width()*pixels,(rect.bottom()-p.y())/rect.height()*pixels);};path.moveTo(pixel(points.front()));for(int i=1;i<points.size();++i)path.lineTo(pixel(points[i]));path.closeSubpath();};ring(outer);for(const auto& h:holes)ring(h);
            auto kind=data::MapAreaKind(areas.integer(0));QColor fill=colors.landuse;if(kind==data::MapAreaKind::Green)fill=colors.green;else if(kind==data::MapAreaKind::Water)fill=colors.water;else if(kind==data::MapAreaKind::Building)fill=colors.building;
            painter.setBrush(fill);painter.setPen(kind==data::MapAreaKind::Building?QPen(colors.buildingEdge,.6):QPen(Qt::NoPen));painter.drawPath(path);
        }
        // Mercator metres -> ground metres at the tile centre.
        const double groundResolution=rect.width()/pixels*std::cos(mapUnproject(rect.center()).y()*std::acos(-1.)/180.);
        QVector<renderer::RoadStroke> strokes;
        while(s.row()){check(token);if(roadCount)++*roadCount;const auto* ptr=static_cast<const char*>(sqlite3_column_blob(s.value,2));QByteArray bytes(ptr,sqlite3_column_bytes(s.value,2));QDataStream stream(bytes);stream.setVersion(QDataStream::Qt_6_4);QVector<QPointF> pts;stream>>pts;
            if(stream.status()!=QDataStream::Ok||pts.size()<2)throw std::runtime_error("金字塔几何缓存损坏");
            auto pixel=[&](QPointF p){return QPointF((p.x()-rect.left())/rect.width()*pixels,(rect.bottom()-p.y())/rect.height()*pixels);};
            QPainterPath path(pixel(pts.front()));QPointF last=pixel(pts.front());
            for(int i=1;i<pts.size();++i){auto p=pixel(pts[i]);if(i==pts.size()-1||QLineF(last,p).length()>=.6/density){path.lineTo(p);last=p;}}
            const int roadClass=roadClassIndex(int(s.integer(0)));
            // An outline as wide as the road itself would turn small streets into dark lines.
            const double width=roadWidthPixels(roadClass,z,groundResolution,s.integer(3)!=0);
            strokes.append({path,width,roadFill(colors,roadClass,z),roadEdge(colors,roadClass,z),.6*width});
        }
        // Tracks on the ground and below it lie under the roads, bridges over them.
        QVector<renderer::RailStroke> lowRails,highRails;
        data::detail::Statement rails(db,"SELECT r.kind,r.service,r.bridge,r.tunnel,r.geometry FROM rail_bounds b JOIN rails r ON r.id=b.id WHERE b.minx<=? AND b.maxx>=? AND b.miny<=? AND b.maxy>=? AND r.z<=? ORDER BY r.tunnel DESC,r.service DESC,r.id");
        rails.real(1,query.right());rails.real(2,query.left());rails.real(3,query.bottom());rails.real(4,query.top());rails.integer(5,z);
        while(rails.row()){
            check(token);auto stroke=railStyle(data::MapRailKind(rails.integer(0)),rails.integer(1)!=0,rails.integer(3)!=0,z);
            QDataStream stream(rails.blob(4));stream.setVersion(QDataStream::Qt_6_4);QVector<QPointF> pts;stream>>pts;
            if(stream.status()!=QDataStream::Ok||pts.size()<2)throw std::runtime_error("铁路几何缓存损坏");
            for(int i=0;i<pts.size();++i){const QPointF p((pts[i].x()-rect.left())/rect.width()*pixels,(rect.bottom()-pts[i].y())/rect.height()*pixels);
                if(i==0||i==pts.size()-1||QLineF(stroke.points.back(),p).length()>=.6/density)stroke.points.append(p);}
            (rails.integer(2)?highRails:lowRails).append(std::move(stroke));
        }
        const QPointF tileOrigin(double(x)*pixels,double(y)*pixels);const QRectF railArea(-16,-16,pixels+32,pixels+32);
        renderer::paintRails(painter,lowRails,tileOrigin,railArea,colors.rail,colors.railGap);
        renderer::paintRoads(painter,strokes,colors.roadEdge,roadCasingPixels(z));
        renderer::paintRails(painter,highRails,tileOrigin,railArea,colors.rail,colors.railGap);
        if(names) {
            // Road and area names share one strict placement (DEC-20261111-1-area-labels-01).
            // Anchors snap to the level's global pixel grid so neighbouring
            // tiles draw a border-crossing name at identical offsets.
            const double resolution=rect.width()/pixels,labelMargin=areaLabelQueryMarginPixels()*resolution;
            QVector<AreaLabelCandidate> candidates;
            for(auto& l:queryAreaLabels(db,rect.adjusted(-labelMargin,-labelMargin,labelMargin,labelMargin),z)){check(token);
                const QPointF global(std::round((l.anchor.x()+world/2)/resolution),std::round((world/2-l.anchor.y())/resolution));
                const double angle=l.road?roadLabelAngle(labelPath(db,l),l.anchor,l.name,resolution):0.;
                candidates.append({std::move(l),global-QPointF(double(x)*pixels,double(y)*pixels),angle});}
            QVector<PlacedAreaLabel> visible;for(auto& l:placeAreaLabels(std::move(candidates)))if(l.bounds().intersects(QRectF(0,0,pixels,pixels)))visible.append(std::move(l));
            paintAreaLabels(painter,visible,colors);
        }
        painter.end();check(token);
        const auto k=key(z,x,y,dark,names),path=directory+"/"+k;QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile file(path);
        if(!file.open(QIODevice::WriteOnly)||!image.save(&file,"PNG")||!file.commit())throw std::runtime_error("地图瓦片缓存写入失败");
        remember(k,image);return image;
    }
    // Geometry of the road a label belongs to, read once per label: every tile
    // around it needs the same direction.
    QVector<QPointF> labelPath(data::detail::Db& db,const AreaLabel& label) {
        {const std::lock_guard lock(pathLock);const auto it=labelPaths.constFind(label.id);if(it!=labelPaths.cend())return *it;}
        auto path=findRoadPath(db,label);
        const std::lock_guard lock(pathLock);if(labelPaths.size()>20000)labelPaths.clear();
        labelPaths.insert(label.id,path);return path;
    }
    // Names in a tilted view, with their road geometry.
    QVector<SceneLabel> sceneLabels(QRectF view,int z,const std::shared_ptr<std::atomic_bool>& token) {
        data::detail::Db db(directory+"/geometry.sqlite",true);auto found=queryAreaLabels(db,view,z);
        // Dense cities have thousands; roads and large areas matter most.
        constexpr int kMost=1500;
        std::sort(found.begin(),found.end(),[](const AreaLabel& a,const AreaLabel& b){return a.road!=b.road?a.road:a.clearance!=b.clearance?a.clearance>b.clearance:a.id<b.id;});
        if(found.size()>kMost)found.resize(kMost);
        QVector<SceneLabel> out;out.reserve(found.size());
        for(auto& l:found){check(token);auto path=l.road?labelPath(db,l):QVector<QPointF>();out.append({std::move(l),std::move(path)});}
        return out;
    }
    void trim() {
        struct File{QString path; qint64 size,time;};QVector<File> files;qint64 total=0;
        QDirIterator it(directory,{"*.png"},QDir::Files,QDirIterator::Subdirectories);
        while(it.hasNext()){it.next();const auto f=it.fileInfo();if(f.isSymLink())continue;files.append({f.absoluteFilePath(),f.size(),f.lastModified().toMSecsSinceEpoch()});total+=f.size();}
        if(total<=diskLimit)return;
        std::sort(files.begin(),files.end(),[](const File&a,const File&b){return a.time<b.time;});
        for(const auto& f:files){if(total<=diskLimit)break;if(QFile::remove(f.path))total-=f.size;}
    }
    // Edge loading (DEC-20261111-1-edge-loading-01): the frame extends
    // kOverscanPixels beyond every edge so a pan shows prepared content; a
    // coarse level (z-2) is generated first for uncovered tiles; missing tiles
    // are generated centre-first and the frame is republished in batches.
    void frame(QRectF requested,QSize requestedSize,bool dark,bool names,const std::shared_ptr<std::atomic_bool>& token,const std::function<void(QImage,QRectF,PyramidStats)>& publish,const std::function<void(QVector<SceneLabel>)>& publishLabels) {
        ensure();check(token);const auto keeps=[&]{return lastDark==dark&&lastNames==names;};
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
            { data::detail::Db db(directory+"/geometry.sqlite",true);data::detail::Statement count(db,"SELECT count(*) FROM bounds WHERE minx<=? AND maxx>=? AND miny<=? AND maxy>=?");count.real(1,requested.right());count.real(2,requested.left());count.real(3,requested.bottom());count.real(4,requested.top());if(count.row())stats.roads=int(count.integer(0)); }
            for(int y=a.y();y<=c.y();++y)for(int x=a.x();x<=c.x();++x){check(token);auto image=cached(z,x,y,dark,names);const bool hit=!image.isNull();bool parentImage=false;QRectF source;
                if(!hit)missing.append({x,y});
                if(image.isNull())for(int parent=z-1;parent>=minimumZoom;--parent){int factor=1<<(z-parent);image=cached(parent,x/factor,y/factor,dark,names);if(!image.isNull()){source=QRectF((x%factor)*double(image.width())/factor,(y%factor)*double(image.width())/factor,double(image.width())/factor,double(image.width())/factor);parentImage=true;++stats.parents;break;}}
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
        if(!names)publishLabels(sceneLabels(view,z+1,token));
        // Centre-first: the visible middle fills before the margins.
        const QPointF centre=requested.center();
        auto byDistance=[&](QVector<QPoint>& tiles,int level){std::sort(tiles.begin(),tiles.end(),[&](QPoint l,QPoint r){return QLineF(tileRect(level,l.x(),l.y()).center(),centre).length()<QLineF(tileRect(level,r.x(),r.y()).center(),centre).length();});};
                auto generateAll=[&](QVector<QPoint> tiles,int level){byDistance(tiles,level);
            // Workers take the tiles in order; this thread keeps publishing what is ready.
            std::exception_ptr failure;std::mutex failureLock;std::atomic_bool stop{false};
            for(auto t:tiles)tilePool.start([&,t]{
                if(stop.load())return;
                try{check(token);generate(level,t.x(),t.y(),dark,names,token);}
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
        trim();
    }
};

double clarityDensity(MapClarity c){return c==MapClarity::High?2.:c==MapClarity::Medium?1.5:1.;}
TilePyramid::TilePyramid(QObject* p,QString root):QObject(p),root_(std::move(root)){pool_.setMaxThreadCount(1);if(root_.isEmpty())root_=QStandardPaths::writableLocation(QStandardPaths::CacheLocation)+"/map-pyramids";}
TilePyramid::~TilePyramid(){if(backend_)backend_->closed->store(true);if(cancel_)cancel_->store(true);pool_.waitForDone();}
void TilePyramid::setDataset(const app::ImportResult& e,std::shared_ptr<const data::OsmxDataset> ds){if(backend_)backend_->closed->store(true);++generation_;if(cancel_)cancel_->store(true);pending_=false;entry_=e;dataset_=ds;hasDataset_=true;backend_=std::make_shared<TileBackend>(e,std::move(ds),root_,clarityDensity(clarity_));}
void TilePyramid::clearDataset(){if(backend_)backend_->closed->store(true);++generation_;if(cancel_)cancel_->store(true);pending_=false;hasDataset_=false;entry_={};dataset_.reset();backend_.reset();view_={};}
QString TilePyramid::cacheDirectory(const app::ImportResult& e)const{return datasetCacheDirectory(e,root_);}
void TilePyramid::discardCache(const QString& directory){
    // Only a namespace directly below the cache root may be removed.
    if(directory.isEmpty()||QFileInfo(directory).absolutePath()!=QDir(root_).absolutePath())return;
    // One worker thread: this runs after a frame that may still write tiles there.
    pool_.start([directory]{QDir(directory).removeRecursively();});
}
void TilePyramid::setClarity(MapClarity c){
    if(c==clarity_)return;
    clarity_=c;
    if(!hasDataset_)return;
    // A fresh backend keeps worker-owned state (memory cache, retained frame) single-threaded.
    backend_->closed->store(true);++generation_;if(cancel_)cancel_->store(true);backend_=std::make_shared<TileBackend>(entry_,dataset_,root_,clarityDensity(c));
    if(view_.isValid()&&!size_.isEmpty()){pending_=true;if(!watcher_)start();}
}
void TilePyramid::request(QRectF v,QSize size,bool dark,bool names){if(!backend_||!v.isValid()||size.isEmpty())return;view_=v;size_=size;dark_=dark;names_=names;++generation_;if(cancel_)cancel_->store(true);pending_=true;if(!watcher_)start();}
void TilePyramid::start(){
    pending_=false;const auto backend=backend_;const auto generation=generation_;const auto view=view_;const auto size=size_;const bool dark=dark_,names=names_;
    auto token=std::make_shared<std::atomic_bool>(false);cancel_=token;auto* watcher=new QFutureWatcher<QString>(this);watcher_=watcher;emit statusChanged(preparingText());
    connect(watcher,&QFutureWatcher<QString>::finished,this,[this,watcher,generation]{auto error=watcher->result();watcher_=nullptr;watcher->deleteLater();if(generation==generation_)emit statusChanged(error);if(pending_)start();});
    watcher->setFuture(QtConcurrent::run(&pool_,[this,backend,generation,view,size,dark,names,token]{try{
        backend->frame(view,size,dark,names,token,[this,generation,token](QImage image,QRectF frameView,PyramidStats stats){QMetaObject::invokeMethod(this,[this,generation,frameView,image,stats,token]{if(generation==generation_&&!token->load())emit frameReady(image,frameView,stats);},Qt::QueuedConnection);},
            [this,generation,token](QVector<SceneLabel> labels){QMetaObject::invokeMethod(this,[this,generation,labels,token]{if(generation==generation_&&!token->load())emit labelsReady(labels);},Qt::QueuedConnection);});
        // Visible work has priority. Idle pre-generation yields after each tile.
        while(backend->nextWarm<backend->warm.size()){check(token);const auto w=backend->warm[backend->nextWarm];backend->generate(w.z,w.x,w.y,w.dark,true,token);++backend->nextWarm;}
        backend->trim();return QString();
    }catch(const std::exception& e){return token->load()?QString():QString::fromUtf8(e.what());}}));
}
}
