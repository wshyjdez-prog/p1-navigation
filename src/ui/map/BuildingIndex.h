#pragma once
// 3D buildings by level-16 tile: the index made from a dataset, and where the open map
// gets them from (this index, or a map server: p1::remote::RemoteBuildings).
// Shared by the desktop program and the map server; needs no OpenGL.
#include "contracts/MapGeometry.h"
#include "pal/linux/renderer/BuildingMesh.h"
#include <QPoint>
#include <QStringList>
#include <atomic>
#include <memory>

namespace p1::data::detail { struct Db; }
namespace p1::ui {
inline constexpr int kBuildingTileZoom=16;
// Increase it when the contents of the index change: height files, rules or format.
// Clients of the map server then load the buildings again.
inline constexpr int kBuildingIndexVersion=1;
inline constexpr char kBuildingAttribution[]="部分建筑高度据 3D-GloBFP 估算";
// Tile of a world position, and the south-west corner of a tile in world metres.
QPoint buildingTileAt(QPointF world);
QPointF buildingTileOrigin(int x,int y);

// Folders with height files (tools/building-heights): P1_BUILDING_HEIGHTS_DIR,
// the installed share directory, then the source tree.
QStringList buildingHeightFolders();
struct BuildingIndexStats { int buildings=0, tagged=0, filled=0, flat=0; };
// Builds the 3D index of a dataset: building outlines with heights, grouped by
// level-16 tile. Heights come from the import, missing ones from the height
// files; buildings without either stay flat and are not stored.
BuildingIndexStats buildBuildingIndex(const app::ImportResult&,std::shared_ptr<const data::OsmxDataset>,
    const QString& path,const QStringList& heightFolders,const std::shared_ptr<std::atomic_bool>& cancel);
// Buildings whose centre lies in the tile, relative to its origin.
QVector<renderer::BuildingShape> readBuildingTile(const QString& path,int x,int y);
QVector<renderer::BuildingShape> readBuildingTile(data::detail::Db& index,int x,int y);

// Everything but the constructor runs on worker threads, load() on several at once.
// Failures throw std::runtime_error with a message for the user.
class BuildingSource {
public:
    using Cancel=std::shared_ptr<std::atomic_bool>;
    virtual ~BuildingSource()=default;
    // Before the first load(); may take seconds.
    virtual void prepare(const Cancel& closed)=0;
    virtual QVector<renderer::BuildingShape> load(int x,int y,const Cancel& cancelled)=0;
    virtual int parallelLoads() const {return 2;}
    // Above 0: a failed load() is tried again after this time (network sources).
    virtual int retryMs() const {return 0;}
};
class LocalBuildings final:public BuildingSource {
public:
    LocalBuildings(app::ImportResult dataset,std::shared_ptr<const data::OsmxDataset> roads,QString directory);
    void prepare(const Cancel& closed) override;
    QVector<renderer::BuildingShape> load(int x,int y,const Cancel& cancelled) override;
    QString path() const;
private:
    app::ImportResult entry_;std::shared_ptr<const data::OsmxDataset> roads_;QString directory_;
};
}
