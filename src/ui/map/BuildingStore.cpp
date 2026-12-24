#include "BuildingStore.h"
#include "TileSource.h"
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <limits>

namespace p1::ui {
namespace {
constexpr double kWorld=kTileWorldMetres;
const double kStep=kWorld/std::ldexp(1.,BuildingStore::kTileZoom);
quint64 tileKey(int x,int y){return quint64(quint32(x))<<32|quint32(y);}
}

BuildingStore::BuildingStore(QObject* parent):QObject(parent){}
BuildingStore::~BuildingStore(){if(cancel_)cancel_->store(true);pool_.clear();pool_.waitForDone();}
void BuildingStore::setDataset(const app::ImportResult& entry,std::shared_ptr<const data::OsmxDataset> dataset,const QString& directory){
    setSource(std::make_shared<LocalBuildings>(entry,std::move(dataset),directory));
}
void BuildingStore::setSource(std::shared_ptr<BuildingSource> source){
    clear();source_=std::move(source);if(!source_)return;
    pool_.setMaxThreadCount(source_->parallelLoads());cancel_=std::make_shared<std::atomic_bool>(false);
}
void BuildingStore::clear(){
    if(cancel_)cancel_->store(true);
    // Workers check the token for every building; the directory may be deleted next.
    pool_.clear();pool_.waitForDone();cancel_.reset();pending_.clear();failed_.clear();meshes_.clear();source_.reset();
    if(index_==Index::Building||problem_)emit statusChanged({});
    index_=Index::None;problem_=false;
}
void BuildingStore::prepareIndex(){
    index_=Index::Building;
    emit statusChanged("正在准备 3D 建筑…");
    pool_.start([this,token=cancel_,source=source_]{
        QString error;
        try{source->prepare(token);}catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        QMetaObject::invokeMethod(this,[this,token,error]{
            if(token->load())return;
            index_=error.isEmpty()?Index::Ready:Index::Failed;emit statusChanged(error.isEmpty()?QString():"3D 建筑不可用："+error);emit ready();
        },Qt::QueuedConnection);
    });
}
void BuildingStore::load(quint64 key,int x,int y,bool simplify){
    pending_.insert(key);
    pool_.start([this,token=cancel_,source=source_,key,x,y,simplify]{
        if(token->load())return;
        auto mesh=std::make_shared<renderer::BuildingMesh>();QString error;
        try{*mesh=renderer::buildMesh(source->load(x,y,token),simplify);}
        catch(const std::exception& e){error=QString::fromUtf8(e.what());if(!token->load())qWarning("3D buildings of tile %d/%d: %s",x,y,e.what());}
        QMetaObject::invokeMethod(this,[this,token,source,key,mesh,error]{
            if(token->load())return;
            pending_.remove(key);
            if(!error.isEmpty()&&source->retryMs()>0){retryLater(key,error);return;}
            // A tile that cannot be read is drawn as empty.
            meshes_.insert(key,new std::shared_ptr<const renderer::BuildingMesh>(mesh),int(mesh->bytes()/1024)+1);
            emit ready();
        },Qt::QueuedConnection);
    });
}
void BuildingStore::retryLater(quint64 key,const QString& error){
    const bool first=failed_.isEmpty();failed_.insert(key);
    if(!problem_){problem_=true;emit statusChanged("3D 建筑暂时无法加载："+error);}
    if(first)QTimer::singleShot(source_->retryMs(),this,[this,token=cancel_]{if(token->load())return;failed_.clear();emit ready();}); // tiles() asks again
}
QVector<renderer::BuildingTile> BuildingStore::tiles(const renderer::MapCamera& camera){
    QVector<renderer::BuildingTile> result;
    if(!cancel_||index_==Index::Failed)return result;
    if(std::log2(kWorld*camera.pixelsPerMetre()/256)<kMinViewZoom){if(problem_){problem_=false;emit statusChanged({});}return result;}
    if(index_==Index::None){prepareIndex();return result;}
    if(index_!=Index::Ready)return result;
    const auto area=camera.footprint(64);const auto box=area.boundingRect();
    const auto a=buildingTileAt({box.left(),box.bottom()}),b=buildingTileAt({box.right(),box.top()});
    const QPointF eye=camera.ground({camera.size.width()/2.,double(camera.size.height())});
    for(int y=a.y();y<=b.y();++y)for(int x=a.x();x<=b.x();++x){
        const auto origin=buildingTileOrigin(x,y);const QRectF tile(origin,QSizeF(kStep,kStep));
        if(area.intersected(QPolygonF(tile)).isEmpty())continue;
        // The simplification must stay below a pixel at the point nearest to the eye.
        const QPointF nearest(std::clamp(eye.x(),tile.left(),tile.right()),std::clamp(eye.y(),tile.top(),tile.bottom()));
        const bool simplify=camera.pixelsPerMetreAt(nearest)*renderer::kLodTolerance<1;
        const auto key=tileKey(x,y)|(simplify?quint64(1)<<63:0);
        if(const auto* mesh=meshes_.object(key)){result.append({key,origin,*mesh});continue;}
        if(!pending_.contains(key)&&!failed_.contains(key))load(key,x,y,simplify);
        // The other level of detail is better than a gap.
        const auto other=key^(quint64(1)<<63);if(const auto* mesh=meshes_.object(other))result.append({other,origin,*mesh});
    }
    if(problem_&&complete()){problem_=false;emit statusChanged({});}
    return result;
}
}
