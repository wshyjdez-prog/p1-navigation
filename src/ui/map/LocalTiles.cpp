#include "LocalTiles.h"

#include "AreaLabels.h"
#include "RoadStyle.h"
#include "TilePyramid.h"
#include "contracts/MapGeometry.h"
#include "data/import/Sqlite.h"
#include "pal/linux/renderer/RoadPainter.h"
#include "ui/common/MapColors.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QLineF>
#include <QLockFile>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace p1::ui {
namespace {
constexpr double world=kTileWorldMetres;
constexpr int pixels=kTilePixels;
constexpr int kStyleVersion=10;
constexpr qint64 diskLimit=2LL*1024*1024*1024;
void check(const TileSource::Cancel& c){if(c->load())throw std::runtime_error("已取消");}
QPoint tileAt(QPointF p,int z){double n=std::ldexp(1.,z);return {std::clamp(int(std::floor((p.x()/world+.5)*n)),0,int(n)-1),std::clamp(int(std::floor((.5-p.y()/world)*n)),0,int(n)-1)};}
}

int tileStyleVersion(){return kStyleVersion;}
QRectF tileRect(int z,int x,int y){double step=world/std::ldexp(1.,z);return {-world/2+x*step,world/2-(y+1)*step,step,step};}

QString tileCacheDirectory(const app::ImportResult& entry,const QString& root) {
    const auto identity=entry.sourceSha256+"/"+entry.datasetId+"/"+entry.cachePath+"/"+QString::number(QFileInfo(entry.cachePath).lastModified().toMSecsSinceEpoch());
    return QDir(root).filePath(QString::fromLatin1(QCryptographicHash::hash(identity.toUtf8(),QCryptographicHash::Sha256).toHex()));
}

std::shared_ptr<TileSource> openLocalTiles(const app::ImportResult& entry,std::shared_ptr<const data::OsmxDataset> roads,const QString& root,double density) {
    return std::make_shared<LocalTiles>(entry,std::move(roads),root,density);
}

LocalTiles::LocalTiles(app::ImportResult e,std::shared_ptr<const data::OsmxDataset> ds,const QString& root,double density,int memoryMiB)
    :TileSource(density),entry_(std::move(e)),roads_(std::move(ds)),memory_(memoryMiB*1024) {
    // Versioned namespaces isolate dataset, coordinate scheme and styles.
    directory_=tileCacheDirectory(entry_,root)+"/xyz-v6-rail";
}

// Tiles are independent, so several are rasterised at once. Half the cores, at
// most four: the UI, matching and routing keep the rest.
int LocalTiles::parallelLoads() const {return std::clamp(QThread::idealThreadCount()/2,1,4);}

void LocalTiles::prepare(const Cancel& token) {
    if(ready_)return;
    check(token);
    if(!QDir().mkpath(directory_))throw std::runtime_error("无法创建地图缓存目录，请检查目录权限和磁盘空间");
    QLockFile lock(directory_+"/build.lock");
    while(!lock.tryLock(100)){check(token);if(lock.error()!=QLockFile::LockFailedError)throw std::runtime_error("无法锁定地图索引缓存，请检查目录权限");}
    const QString path=directory_+"/geometry.sqlite";
    bool complete=false;
    if(QFileInfo::exists(path)) {
        try{data::detail::Db db(path,true);data::detail::Statement s(db,"SELECT value FROM metadata WHERE key='complete'");if(s.row()&&s.text(0)=="1")complete=true;}catch(const std::exception&){}
    }
    if(!complete)buildIndex(path,token);
    {   // Where anything is drawn at all, for covers().
        data::detail::Db db(path,true);double left=1e100,right=-1e100,low=1e100,high=-1e100;
        for(const char* table:{"bounds","area_bounds","rail_bounds"}) {
            data::detail::Statement s(db,(QByteArray("SELECT min(minx),max(maxx),min(miny),max(maxy) FROM ")+table).constData());
            if(!s.row()||s.isNull(0))continue;
            left=std::min(left,s.real(0));right=std::max(right,s.real(1));low=std::min(low,s.real(2));high=std::max(high,s.real(3));
        }
        if(left<=right)extent_=QRectF(QPointF(left,low),QPointF(right,high));
    }
    ready_=true;
}

void LocalTiles::buildIndex(const QString& path,const Cancel& token) {
    const QString temporary=directory_+"/geometry.build.sqlite";QFile::remove(temporary);
    try{
        {data::detail::Db db(temporary);db.exec("PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; BEGIN; CREATE TABLE metadata(key TEXT PRIMARY KEY,value TEXT); CREATE TABLE roads(id INTEGER PRIMARY KEY,z INTEGER,name TEXT,geometry BLOB,link INTEGER); CREATE VIRTUAL TABLE bounds USING rtree(id,minx,maxx,miny,maxy);");
        data::detail::Statement insert(db,"INSERT INTO roads VALUES(?,?,?,?,?)"),bounds(db,"INSERT INTO bounds VALUES(?,?,?,?,?)");qint64 id=0;
        AreaLabelWriter labelWriter(db);
        data::visitMapRoads(entry_,roads_,[&](const data::MapRoad& r){check(token);QByteArray bytes;QDataStream stream(&bytes,QIODevice::WriteOnly);stream.setVersion(QDataStream::Qt_6_4);QRectF box;bool first=true;
            QVector<QPointF> points;points.reserve(r.points.size());for(auto geo:r.points){const auto p=mapProject(geo);points.append(p);if(first){box=QRectF(p,QSizeF(0,0));first=false;}else{box=QRectF(QPointF(std::min(box.left(),p.x()),std::min(box.top(),p.y())),QPointF(std::max(box.right(),p.x()),std::max(box.bottom(),p.y())));}}
            stream<<points;insert.integer(1,++id);insert.integer(2,r.minZoom);insert.text(3,r.name);insert.integer(5,r.link);
            data::detail::error(db.value,sqlite3_bind_blob(insert.value,4,bytes.constData(),int(bytes.size()),SQLITE_TRANSIENT));insert.insert();
            bounds.integer(1,id);bounds.real(2,box.left());bounds.real(3,box.right());bounds.real(4,box.top());bounds.real(5,box.bottom());bounds.insert();
            if(auto label=makeRoadLabel(r.minZoom,r.name,points))labelWriter.add(*label);
        },token);
        db.exec("CREATE TABLE rails(id INTEGER PRIMARY KEY,z INTEGER,kind INTEGER,service INTEGER,bridge INTEGER,tunnel INTEGER,geometry BLOB); CREATE VIRTUAL TABLE rail_bounds USING rtree(id,minx,maxx,miny,maxy);");
        data::detail::Statement railInsert(db,"INSERT INTO rails VALUES(?,?,?,?,?,?,?)"),railBounds(db,"INSERT INTO rail_bounds VALUES(?,?,?,?,?)");qint64 railId=0;
        data::visitMapRails(entry_,roads_,[&](const data::MapRail& r){check(token);QVector<QPointF> points;points.reserve(r.points.size());double minx=1e100,miny=1e100,maxx=-1e100,maxy=-1e100;
            for(auto geo:r.points){const auto p=mapProject(geo);points.append(p);minx=std::min(minx,p.x());maxx=std::max(maxx,p.x());miny=std::min(miny,p.y());maxy=std::max(maxy,p.y());}
            QByteArray bytes;QDataStream stream(&bytes,QIODevice::WriteOnly);stream.setVersion(QDataStream::Qt_6_4);stream<<points;
            railInsert.integer(1,++railId);railInsert.integer(2,r.minZoom);railInsert.integer(3,int(r.kind));railInsert.integer(4,r.service);railInsert.integer(5,r.bridge);railInsert.integer(6,r.tunnel);
            data::detail::error(db.value,sqlite3_bind_blob(railInsert.value,7,bytes.constData(),int(bytes.size()),SQLITE_TRANSIENT));railInsert.insert();
            railBounds.integer(1,railId);railBounds.real(2,minx);railBounds.real(3,maxx);railBounds.real(4,miny);railBounds.real(5,maxy);railBounds.insert();
        },token);
        db.exec("CREATE TABLE areas(id INTEGER PRIMARY KEY,kind INTEGER,z INTEGER,geometry BLOB); CREATE VIRTUAL TABLE area_bounds USING rtree(id,minx,maxx,miny,maxy);");
        data::detail::Statement areaInsert(db,"INSERT INTO areas VALUES(?,?,?,?)"),areaBounds(db,"INSERT INTO area_bounds VALUES(?,?,?,?,?)");qint64 areaId=0;
        const auto areaStats=data::visitMapAreas(entry_,roads_,[&](const data::MapArea& a){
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
}

bool LocalTiles::covers(const TileId& t) const {
    const auto rect=tileRect(t.z,t.x,t.y);const double margin=(areaLabelQueryMarginPixels()+16)*rect.width()/pixels;
    return extent_.isValid()&&rect.adjusted(-margin,-margin,margin,margin).intersects(extent_);
}

// Entire imported coverage, bounded work: low levels first. Large
// extracts retain lazy tiles beyond the explicit warm-up budget.
QVector<TileId> LocalTiles::warmUp() const {
    QVector<TileId> warm;
    const auto b=entry_.hasBounds?data::OsmxBounds{entry_.minLat,entry_.minLon,entry_.maxLat,entry_.maxLon,true}:(roads_?roads_->bounds():data::OsmxBounds{});
    if(b.valid)for(int z=8;z<=10;++z){auto a=tileAt(mapProject({b.minLon,b.maxLat}),z),c=tileAt(mapProject({b.maxLon,b.minLat}),z);
        for(int y=a.y();y<=c.y()&&warm.size()<4096;++y)for(int x=a.x();x<=c.x()&&warm.size()<4096;++x){warm.append({z,x,y,false,true});warm.append({z,x,y,true,true});}}
    return warm;
}

int LocalTiles::roadCount(const QRectF& requested) {
    data::detail::Db db(directory_+"/geometry.sqlite",true);data::detail::Statement count(db,"SELECT count(*) FROM bounds WHERE minx<=? AND maxx>=? AND miny<=? AND maxy>=?");
    count.real(1,requested.right());count.real(2,requested.left());count.real(3,requested.bottom());count.real(4,requested.top());
    return count.row()?int(count.integer(0)):0;
}

// Raster style changes do not invalidate the expensive geometry index.
QString LocalTiles::key(const TileId& t) const {return QString("raster-style%7%6-d%5/%1/%2/%3/%4.png").arg(t.dark?"dark":"light").arg(t.z).arg(t.x).arg(t.y).arg(pixelSize()).arg(t.names?"":"-plain").arg(kStyleVersion);}
void LocalTiles::remember(const QString& k,const QImage& image){const std::lock_guard lock(cacheLock_);memory_.insert(k,new QImage(image),int(image.sizeInBytes()/1024));}

QImage LocalTiles::cached(const TileId& t) {
    auto k=key(t);{const std::lock_guard lock(cacheLock_);if(auto* image=memory_.object(k))return *image;}
    const auto path=directory_+"/"+k;QImage image(path);
    if(image.size()!=QSize(pixelSize(),pixelSize()))return {};
    remember(k,image);
    QFile file(path);if(file.open(QIODevice::ReadOnly))file.setFileTime(QDateTime::currentDateTimeUtc(),QFileDevice::FileModificationTime);
    return image;
}

QByteArray LocalTiles::png(const TileId& t,const Cancel& token) {
    // Twice: the file can be trimmed between drawing and reading.
    for(int attempt=0;attempt<2;++attempt) {
        QFile file(directory_+"/"+key(t));
        if(file.open(QIODevice::ReadOnly)){file.setFileTime(QDateTime::currentDateTimeUtc(),QFileDevice::FileModificationTime);if(auto bytes=file.readAll();!bytes.isEmpty())return bytes;}
        load(t,token);
    }
    throw std::runtime_error("地图瓦片缓存读取失败");
}

QImage LocalTiles::load(const TileId& tile,const Cancel& token) {
    check(token);auto image=cached(tile);if(!image.isNull())return image;
    const auto [z,x,y,dark,names]=tile;
    const auto rect=tileRect(z,x,y);const double margin=rect.width()*16/pixels;auto query=rect.adjusted(-margin,-margin,margin,margin);
    data::detail::Db db(directory_+"/geometry.sqlite",true);
    sqlite3_progress_handler(db.value,1000,[](void* p){return static_cast<std::atomic_bool*>(p)->load()?1:0;},token.get());
    data::detail::Statement s(db,"SELECT r.z,r.name,r.geometry,r.link FROM bounds b JOIN roads r ON r.id=b.id WHERE b.minx<=? AND b.maxx>=? AND b.miny<=? AND b.maxy>=? AND r.z<=? ORDER BY r.z DESC,r.id");
    s.real(1,query.right());s.real(2,query.left());s.real(3,query.bottom());s.real(4,query.top());s.integer(5,z);
    image=QImage(pixelSize(),pixelSize(),QImage::Format_ARGB32_Premultiplied);auto colors=mapColors(dark);image.fill(colors.land);QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
    // All drawing stays in the logical 256 px tile space.
    painter.scale(density(),density());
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
    while(s.row()){check(token);const auto* ptr=static_cast<const char*>(sqlite3_column_blob(s.value,2));QByteArray bytes(ptr,sqlite3_column_bytes(s.value,2));QDataStream stream(bytes);stream.setVersion(QDataStream::Qt_6_4);QVector<QPointF> pts;stream>>pts;
        if(stream.status()!=QDataStream::Ok||pts.size()<2)throw std::runtime_error("金字塔几何缓存损坏");
        auto pixel=[&](QPointF p){return QPointF((p.x()-rect.left())/rect.width()*pixels,(rect.bottom()-p.y())/rect.height()*pixels);};
        QPainterPath path(pixel(pts.front()));QPointF last=pixel(pts.front());
        for(int i=1;i<pts.size();++i){auto p=pixel(pts[i]);if(i==pts.size()-1||QLineF(last,p).length()>=.6/density()){path.lineTo(p);last=p;}}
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
            if(i==0||i==pts.size()-1||QLineF(stroke.points.back(),p).length()>=.6/density())stroke.points.append(p);}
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
    // A painted QImage keeps its paint engine with all working buffers, 1.7 MB on
    // average here: the cache would hold several times its limit. A copy has none.
    image=image.copy();
    const auto k=key(tile),path=directory_+"/"+k;QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly)||!image.save(&file,"PNG")||!file.commit())throw std::runtime_error("地图瓦片缓存写入失败");
    remember(k,image);return image;
}

// Geometry of the road a label belongs to, read once per label: every tile
// around it needs the same direction.
QVector<QPointF> LocalTiles::labelPath(data::detail::Db& db,const AreaLabel& label) {
    {const std::lock_guard lock(pathLock_);const auto it=labelPaths_.constFind(label.id);if(it!=labelPaths_.cend())return *it;}
    auto path=findRoadPath(db,label);
    const std::lock_guard lock(pathLock_);if(labelPaths_.size()>20000)labelPaths_.clear();
    labelPaths_.insert(label.id,path);return path;
}

// Names in a tilted view, with their road geometry.
QVector<SceneLabel> LocalTiles::sceneLabels(const QRectF& view,int z,const Cancel& token) {
    data::detail::Db db(directory_+"/geometry.sqlite",true);auto found=queryAreaLabels(db,view,z);
    // Dense cities have thousands; roads and large areas matter most.
    constexpr int kMost=1500;
    std::sort(found.begin(),found.end(),[](const AreaLabel& a,const AreaLabel& b){return a.road!=b.road?a.road:a.clearance!=b.clearance?a.clearance>b.clearance:a.id<b.id;});
    if(found.size()>kMost)found.resize(kMost);
    QVector<SceneLabel> out;out.reserve(found.size());
    for(auto& l:found){check(token);auto path=l.road?labelPath(db,l):QVector<QPointF>();out.append({std::move(l),std::move(path)});}
    return out;
}

void LocalTiles::trim() {trimTileCache(directory_,diskLimit);}

void trimTileCache(const QString& directory,qint64 limit) {
    struct File{QString path; qint64 size,time;};QVector<File> files;qint64 total=0;
    QDirIterator it(directory,{"*.png"},QDir::Files,QDirIterator::Subdirectories);
    while(it.hasNext()){it.next();const auto f=it.fileInfo();if(f.isSymLink())continue;files.append({f.absoluteFilePath(),f.size(),f.lastModified().toMSecsSinceEpoch()});total+=f.size();}
    if(total<=limit)return;
    std::sort(files.begin(),files.end(),[](const File&a,const File&b){return a.time<b.time;});
    for(const auto& f:files){if(total<=limit)break;if(QFile::remove(f.path))total-=f.size;}
}
}
