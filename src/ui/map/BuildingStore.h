#pragma once
#include "contracts/MapGeometry.h"
#include "pal/linux/renderer/BuildingLayer.h"
#include <QCache>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <atomic>
#include <memory>

namespace p1::ui {
// Folders with height files (tools/building-heights): P1_BUILDING_HEIGHTS_DIR,
// the installed share directory, then the source tree.
QStringList buildingHeightFolders();
struct BuildingIndexStats { int buildings=0, tagged=0, filled=0, flat=0; };
// Builds the 3D index of a dataset: building outlines with heights, grouped by
// level-16 tile. Heights come from the import, missing ones from the height
// files; buildings without either stay flat and are not stored.
BuildingIndexStats buildBuildingIndex(const app::ImportResult&,std::shared_ptr<const data::OsmxDataset>,
    const QString& path,const QStringList& heightFolders,const std::shared_ptr<std::atomic_bool>& cancel);
QVector<renderer::BuildingShape> readBuildingTile(const QString& path,int x,int y);

// 3D buildings of the open map. The index is built when 3D is first shown;
// meshes are made on worker threads. GUI thread only, apart from the workers.
class BuildingStore final:public QObject {
    Q_OBJECT
public:
    static constexpr int kTileZoom=16;
    static constexpr int kMinViewZoom=16; // buildings appear from this map level on
    explicit BuildingStore(QObject* parent=nullptr);
    ~BuildingStore() override;
    void setDataset(const app::ImportResult&,std::shared_ptr<const data::OsmxDataset>,const QString& cacheDirectory);
    void clear();
    // Meshes for the view that are ready; the others are prepared and announced by ready().
    QVector<renderer::BuildingTile> tiles(const renderer::MapCamera& camera);
    bool complete() const {return pending_.isEmpty();}
    qint64 meshBytes() const {return qint64(meshes_.totalCost())*1024;}
signals:
    void ready();
    void statusChanged(const QString& text); // empty when there is nothing to say
private:
    void prepareIndex();
    void load(quint64 key,int x,int y,bool simplify);
    QThreadPool pool_;
    std::shared_ptr<std::atomic_bool> cancel_;
    app::ImportResult entry_;std::shared_ptr<const data::OsmxDataset> dataset_;QString directory_;
    enum class Index {None,Building,Ready,Failed} index_=Index::None;
    QCache<quint64,std::shared_ptr<const renderer::BuildingMesh>> meshes_{48*1024}; // KiB
    QSet<quint64> pending_;
};
}
