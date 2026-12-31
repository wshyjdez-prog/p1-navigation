#pragma once
// 在线地图：底图、搜索和规划都由 p1-map-server 完成，本机不需要地图数据。
// 与本地地图实现同一接口（MapDataSource），地图页的绘制和操作完全共用。
// 平面底图由服务器画成图片，本机只下载、拼接和缩放，不画道路、水面和地名（测试 flatMapIsDrawnByTheServer）。
// 3D 城市由服务器提供建筑和地名数据，在本机绘制。
#include "app/MapDataSource.h"
#include "protocol/Protocol.h"
#include "remote/ApiClient.h"
#include "ui/map/BuildingIndex.h"
#include "ui/map/MapVectorTile.h"
#include "ui/map/TileSource.h"

#include <QCache>

#include <mutex>

namespace p1::remote {

class RemoteMap final : public app::MapDataSource {
public:
    // offer 必须带有 tiles。center：打开时显示的位置，x=经度，y=纬度。
    RemoteMap(std::shared_ptr<ApiClient> client, protocol::DatasetOffer offer, QPointF center);
    app::WorkflowResult planRoute(const app::RoutePlanRequest& request, const Cancel& cancelled) const override;
    QVector<data::PoiHit> searchPlaces(const QString& text, QPointF origin, int limit, const Cancel& cancelled) const override;
    QStringList placeNames(QPointF origin, int limit, const Cancel& cancelled) const override;
    protocol::VoiceReply understand(const QStringList& heard, const app::VoiceSituation& situation, const Cancel& cancelled) const override;
    std::shared_ptr<ui::TileSource> openTiles(const QString& cacheRoot, double density) const override;
    std::shared_ptr<ui::BuildingSource> openBuildings(const QString& cacheRoot) const override;
    std::unique_ptr<app::NavigationRun> createNavigation(app::NavigationWorkflow* flow) const override;

private:
    std::shared_ptr<ApiClient> client_;
    protocol::DatasetOffer offer_;
};

// 一张在线地图的缓存目录，底图和矢量瓦片共用；地图更新后整个换掉。
class RemoteCache {
public:
    RemoteCache(const ApiClient& client, const QString& datasetId, QString revision, const QString& cacheRoot);
    // 建立目录，并删除同一服务器、同一城市的旧版本。
    void prepare() const;
    const QString& directory() const { return directory_; }

private:
    QString dataset_, revision_, directory_;
};

// 矢量瓦片：下载、磁盘缓存与解码；可被多个线程同时使用。
class RemoteVectorTiles {
public:
    RemoteVectorTiles(std::shared_ptr<ApiClient> client, QString datasetId, protocol::VectorTileInfo info, const RemoteCache& cache);
    // 范围之外的瓦片返回空内容。
    ui::TileContent load(int z, int x, int y, const ApiClient::Cancel& cancelled) const;

private:
    std::shared_ptr<ApiClient> client_;
    QString datasetId_, directory_;
    protocol::VectorTileInfo info_;
};

class RemoteBuildings final : public ui::BuildingSource {
public:
    RemoteBuildings(RemoteCache cache, RemoteVectorTiles tiles) : cache_(std::move(cache)), tiles_(std::move(tiles)) {}
    void prepare(const Cancel&) override { cache_.prepare(); }
    QVector<renderer::BuildingShape> load(int x, int y, const Cancel& cancelled) override { return tiles_.load(ui::kBuildingTileZoom, x, y, cancelled).own; }
    int parallelLoads() const override { return 4; }
    int retryMs() const override { return 5000; }

private:
    RemoteCache cache_;
    RemoteVectorTiles tiles_;
};

class RemoteTiles final : public ui::TileSource {
public:
    // vector 为空：服务端没有单独的地名，倾斜视图不会用到。
    RemoteTiles(std::shared_ptr<ApiClient> client, QString datasetId, protocol::TileInfo info, std::optional<protocol::VectorTileInfo> vector, const QString& cacheRoot, double density);
    void prepare(const Cancel& closed) override;
    QImage cached(const ui::TileId& tile) override;
    QImage load(const ui::TileId& tile, const Cancel& cancelled) override;
    QVector<ui::SceneLabel> sceneLabels(const QRectF& view, int z, const Cancel& cancelled) override;
    void trim() override;
    int parallelLoads() const override { return 6; }  // 与一个服务器的最大连接数相同
    int retryMs() const override { return 5000; }

private:
    QString file(const ui::TileId& tile) const;
    void remember(const QString& file, const QImage& image);

    std::shared_ptr<ApiClient> client_;
    QString datasetId_;
    protocol::TileInfo info_;
    RemoteCache cache_;
    std::optional<RemoteVectorTiles> vector_;
    QCache<quint64, QVector<ui::SceneLabel>> labels_{64};  // 最近的地名瓦片；只由一个线程使用
    std::mutex lock_;
    QCache<QString, QImage> memory_{128 * 1024};
};

}  // namespace p1::remote
