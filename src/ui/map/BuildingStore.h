#pragma once
#include "BuildingIndex.h"
#include "pal/linux/renderer/BuildingLayer.h"
#include <QCache>
#include <QObject>
#include <QSet>
#include <QThreadPool>

namespace p1::ui {
// 3D buildings of the open map. The source is prepared when 3D is first shown;
// meshes are made on worker threads. GUI thread only, apart from the workers.
class BuildingStore final:public QObject {
    Q_OBJECT
public:
    static constexpr int kTileZoom=kBuildingTileZoom;
    static constexpr int kMinViewZoom=16; // buildings appear from this map level on
    explicit BuildingStore(QObject* parent=nullptr);
    ~BuildingStore() override;
    void setSource(std::shared_ptr<BuildingSource> source); // null: no buildings
    void setDataset(const app::ImportResult&,std::shared_ptr<const data::OsmxDataset>,const QString& cacheDirectory);
    void clear();
    // Meshes for the view that are ready; the others are prepared and announced by ready().
    QVector<renderer::BuildingTile> tiles(const renderer::MapCamera& camera);
    bool complete() const {return pending_.isEmpty()&&failed_.isEmpty();}
    bool retrying() const {return problem_;} // the status is a loading problem that may pass by itself
    qint64 meshBytes() const {return qint64(meshes_.totalCost())*1024;}
signals:
    void ready();
    void statusChanged(const QString& text); // empty when there is nothing to say
private:
    void prepareIndex();
    void load(quint64 key,int x,int y,bool simplify);
    void retryLater(quint64 key,const QString& error);
    QThreadPool pool_;
    std::shared_ptr<std::atomic_bool> cancel_;
    std::shared_ptr<BuildingSource> source_;
    enum class Index {None,Building,Ready,Failed} index_=Index::None;
    QCache<quint64,std::shared_ptr<const renderer::BuildingMesh>> meshes_{48*1024}; // KiB
    QSet<quint64> pending_,failed_; // failed_: waiting to be tried again
    bool problem_=false; // a loading problem is on display
};
}
