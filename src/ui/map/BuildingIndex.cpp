#include "BuildingIndex.h"
#include "LocalTiles.h"
#include "TilePyramid.h"
#include "data/import/Sqlite.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QPolygonF>
#include <QSet>
#include <cmath>
#include <cstring>

namespace p1::ui {
namespace {
constexpr double kWorld=kTileWorldMetres;
const double kStep=kWorld/std::ldexp(1.,kBuildingTileZoom);
quint64 tileKey(int x,int y){return quint64(quint32(x))<<32|quint32(y);}
qint64 objectKey(int type,qint64 id){return id*4+type;}
void check(const std::shared_ptr<std::atomic_bool>& c){if(c&&c->load())throw std::runtime_error("已取消");}
double ringArea(const QVector<QPointF>& r){double s=0;for(int i=0,j=int(r.size())-1;i<r.size();j=i++)s+=(r[j].x()-r[0].x())*(r[i].y()-r[0].y())-(r[i].x()-r[0].x())*(r[j].y()-r[0].y());return std::abs(s)/2;}
bool inside(QPointF p,const QVector<QPointF>& ring){bool in=false;for(int i=0,j=int(ring.size())-1;i<ring.size();j=i++){const auto a=ring[i],b=ring[j];
    if((a.y()>p.y())!=(b.y()>p.y())&&p.x()<(b.x()-a.x())*(p.y()-a.y())/(b.y()-a.y())+a.x())in=!in;}return in;}

// Heights of the files whose area overlaps the dataset.
struct Filled {float height,base;bool replaces;};
QHash<qint64,Filled> readHeights(const app::ImportResult& entry,const QStringList& folders,const std::shared_ptr<std::atomic_bool>& cancel) {
    QHash<qint64,Filled> result;QSet<QString> seen;
    for(const auto& folder:folders)for(const auto& file:QDir(folder).entryInfoList({"*.sqlite"},QDir::Files,QDir::Name)) {
        if(seen.contains(file.fileName()))continue;
        seen.insert(file.fileName());
        try {
            data::detail::Db db(file.absoluteFilePath(),true);
            data::detail::Statement area(db,"SELECT value FROM metadata WHERE key='bounds'");if(!area.row())continue;
            const auto b=QJsonDocument::fromJson(area.text(0).toUtf8()).array();if(b.size()!=4)continue;
            if(entry.hasBounds&&(b[0].toDouble()>entry.maxLon||b[2].toDouble()<entry.minLon||b[1].toDouble()>entry.maxLat||b[3].toDouble()<entry.minLat))continue;
            data::detail::Statement rows(db,"SELECT osm_type,osm_id,height_dm,base_dm,source FROM heights");
            while(rows.row()){check(cancel);
                result.insert(objectKey(int(rows.integer(0)),rows.integer(1)),{float(rows.integer(2))/10,float(rows.integer(3))/10,rows.integer(4)==3});}
        }catch(const std::exception& e){check(cancel);qWarning("Building heights %s: %s",qPrintable(file.fileName()),e.what());}
    }
    return result;
}
template <typename T> void put(QByteArray& out,T value){out.append(reinterpret_cast<const char*>(&value),sizeof(T));}
struct Reader {
    const char* at;const char* end;
    template <typename T> T take(){if(end-at<qint64(sizeof(T)))throw std::runtime_error("3D 建筑索引损坏");T v;std::memcpy(&v,at,sizeof(T));at+=sizeof(T);return v;}
};
}
QPoint buildingTileAt(QPointF p) {
    const int last=(1<<kBuildingTileZoom)-1;
    return {std::clamp(int(std::floor((p.x()+kWorld/2)/kStep)),0,last),std::clamp(int(std::floor((kWorld/2-p.y())/kStep)),0,last)};
}
QPointF buildingTileOrigin(int x,int y) {return {-kWorld/2+x*kStep,kWorld/2-(y+1)*kStep};}
QStringList buildingHeightFolders() {
    QStringList folders;const auto set=qEnvironmentVariable("P1_BUILDING_HEIGHTS_DIR");if(!set.isEmpty())folders.append(set);
    folders.append(QCoreApplication::applicationDirPath()+"/../share/p1-navigation/building-heights");
#ifdef P1_BUILDING_HEIGHTS_SOURCE_DIR
    folders.append(QStringLiteral(P1_BUILDING_HEIGHTS_SOURCE_DIR));
#endif
    return folders;
}
BuildingIndexStats buildBuildingIndex(const app::ImportResult& entry,std::shared_ptr<const data::OsmxDataset> dataset,
    const QString& path,const QStringList& heightFolders,const std::shared_ptr<std::atomic_bool>& cancel) {
    struct Item {QVector<QPointF> outer;QVector<QVector<QPointF>> holes;float height,base;bool part,skip=false;};
    const auto filled=readHeights(entry,heightFolders,cancel);
    BuildingIndexStats stats;std::vector<Item> items;std::vector<int> parts;
    data::visitMapAreas(entry,std::move(dataset),[&](const data::MapArea& a){
        if(a.kind!=data::MapAreaKind::Building)return;
        check(cancel);++stats.buildings;Item item{{},{},a.height,a.base,a.part};
        const auto it=filled.constFind(objectKey(a.osmType,a.osmId));
        if(it!=filled.cend()&&(item.height<=0||it->replaces)){item.height=it->height;item.base=it->base;++stats.filled;}
        else if(item.height>0)++stats.tagged;
        for(auto geo:a.outer)item.outer.append(mapProject(geo));
        for(const auto& ring:a.holes){QVector<QPointF> h;for(auto geo:ring)h.append(mapProject(geo));item.holes.append(std::move(h));}
        if(item.part)parts.push_back(int(items.size()));
        items.push_back(std::move(item));
    },cancel);
    // Simple 3D Buildings: parts replace the outline they cover. A part without
    // a height of its own takes the one of the outline.
    if(!parts.empty()) {
        QHash<quint64,QVector<int>> outlines;
        auto cell=[](QPointF p){return tileKey(int(std::floor(p.x()/200))+(1<<30),int(std::floor(p.y()/200))+(1<<30));};
        std::vector<QRectF> boxes(items.size());
        for(size_t i=0;i<items.size();++i){check(cancel);boxes[i]=QPolygonF(items[i].outer).boundingRect();
            if(!items[i].part)for(double x=std::floor(boxes[i].left()/200)*200;x<=boxes[i].right();x+=200)for(double y=std::floor(boxes[i].top()/200)*200;y<=boxes[i].bottom();y+=200)outlines[cell({x+1,y+1})].append(int(i));}
        QHash<int,double> covered;
        for(int p:parts){check(cancel);auto& part=items[size_t(p)];const auto centre=boxes[size_t(p)].center();
            for(int o:outlines.value(cell(centre))){auto& outline=items[size_t(o)];
                if(!boxes[size_t(o)].contains(centre)||!inside(centre,outline.outer))continue;
                if(part.height<=0)part.height=outline.height;
                if(part.height>part.base)covered[o]+=ringArea(part.outer);
                break;}}
        for(auto it=covered.cbegin();it!=covered.cend();++it)if(it.value()>=.5*ringArea(items[size_t(it.key())].outer))items[size_t(it.key())].skip=true;
    }
    QHash<quint64,QByteArray> tiles;
    for(const auto& item:items) {
        check(cancel);if(item.skip)continue;
        if(item.height<=item.base){++stats.flat;continue;}
        const auto tile=buildingTileAt(QPolygonF(item.outer).boundingRect().center());const auto origin=buildingTileOrigin(tile.x(),tile.y());
        QByteArray bytes;put(bytes,item.height);put(bytes,item.base);put(bytes,quint32(item.holes.size()+1));bool fits=true;
        auto ring=[&](const QVector<QPointF>& points){put(bytes,quint32(points.size()));
            for(const auto& p:points){const double x=std::round((p.x()-origin.x())/renderer::kMeshUnit),y=std::round((p.y()-origin.y())/renderer::kMeshUnit);
                fits=fits&&std::abs(x)<=32767&&std::abs(y)<=32767;put(bytes,qint16(std::clamp(x,-32767.,32767.)));put(bytes,qint16(std::clamp(y,-32767.,32767.)));}};
        ring(item.outer);for(const auto& hole:item.holes)ring(hole);
        if(fits)tiles[tileKey(tile.x(),tile.y())].append(bytes);else ++stats.flat; // over 1.6 km long
    }
    const auto temporary=path+".build";QFile::remove(temporary);
    try {
        {data::detail::Db db(temporary);
        db.exec("PRAGMA journal_mode=OFF; PRAGMA synchronous=OFF; BEGIN; CREATE TABLE tiles(x INTEGER,y INTEGER,data BLOB NOT NULL,PRIMARY KEY(x,y)); CREATE TABLE metadata(key TEXT PRIMARY KEY,value TEXT);");
        data::detail::Statement insert(db,"INSERT INTO tiles VALUES(?,?,?)");
        for(auto it=tiles.cbegin();it!=tiles.cend();++it){check(cancel);insert.integer(1,qint64(it.key()>>32));insert.integer(2,qint64(it.key()&0xffffffffu));insert.blob(3,it.value());insert.insert();}
        data::detail::Statement meta(db,"INSERT INTO metadata VALUES(?,?)");
        for(const auto& [key,value]:{std::pair{"buildings",stats.buildings},std::pair{"tagged",stats.tagged},std::pair{"filled",stats.filled},std::pair{"flat",stats.flat},std::pair{"complete",1}}){
            meta.text(1,key);meta.text(2,QString::number(value));meta.insert();}
        db.exec("COMMIT;");}
        QFile::remove(path);if(!QFile::rename(temporary,path))throw std::runtime_error("无法保存 3D 建筑索引，请检查磁盘空间");
    }catch(...){QFile::remove(temporary);throw;}
    return stats;
}
QVector<renderer::BuildingShape> readBuildingTile(const QString& path,int x,int y) {data::detail::Db db(path,true);return readBuildingTile(db,x,y);}
QVector<renderer::BuildingShape> readBuildingTile(data::detail::Db& db,int x,int y) {
    data::detail::Statement row(db,"SELECT data FROM tiles WHERE x=? AND y=?");row.integer(1,x);row.integer(2,y);
    QVector<renderer::BuildingShape> result;if(!row.row())return result;
    const auto bytes=row.blob(0);Reader in{bytes.constData(),bytes.constData()+bytes.size()};
    while(in.at<in.end){
        renderer::BuildingShape b;b.height=in.take<float>();b.base=in.take<float>();const auto rings=in.take<quint32>();
        for(quint32 r=0;r<rings;++r){const auto count=in.take<quint32>();if(qint64(count)*4>in.end-in.at)throw std::runtime_error("3D 建筑索引损坏");
            QVector<QPointF> ring;ring.reserve(count);
            for(quint32 i=0;i<count;++i){const auto px=in.take<qint16>(),py=in.take<qint16>();ring.append({px*renderer::kMeshUnit,py*renderer::kMeshUnit});}
            if(r==0)b.outer=std::move(ring);else b.holes.append(std::move(ring));}
        result.append(std::move(b));
    }
    return result;
}

LocalBuildings::LocalBuildings(app::ImportResult dataset,std::shared_ptr<const data::OsmxDataset> roads,QString directory)
    :entry_(std::move(dataset)),roads_(std::move(roads)),directory_(std::move(directory)) {}
QString LocalBuildings::path() const {return directory_+QStringLiteral("/buildings-%1.sqlite").arg(kBuildingIndexVersion);}
void LocalBuildings::prepare(const Cancel& token) {
    if(!QDir().mkpath(directory_))throw std::runtime_error("无法创建地图缓存目录，请检查目录权限和磁盘空间");
    QLockFile lock(directory_+"/buildings.lock");while(!lock.tryLock(100))check(token);
    bool ready=false;
    if(QFileInfo::exists(path()))try{data::detail::Db db(path(),true);data::detail::Statement s(db,"SELECT value FROM metadata WHERE key='complete'");ready=s.row();}catch(const std::exception&){}
    if(!ready)buildBuildingIndex(entry_,roads_,path(),buildingHeightFolders(),token);
}
QVector<renderer::BuildingShape> LocalBuildings::load(int x,int y,const Cancel&) {return readBuildingTile(path(),x,y);}
}
