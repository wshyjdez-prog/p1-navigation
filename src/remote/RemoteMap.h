#pragma once
// 在线地图：底图、搜索和规划都由 p1-map-server 完成，本机不需要地图数据。
// 与本地地图实现同一接口（MapDataSource），地图页的绘制和操作完全共用。
#include "app/MapDataSource.h"
#include "protocol/Protocol.h"
#include "remote/ApiClient.h"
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
    protocol::VoiceReply understand(const QString& text, const app::VoiceSituation& situation, const Cancel& cancelled) const override;
    std::shared_ptr<ui::TileSource> openTiles(const QString& cacheRoot, double density) const override;
    std::unique_ptr<app::NavigationRun> createNavigation(app::NavigationWorkflow* flow) const override;

private:
    std::shared_ptr<ApiClient> client_;
    protocol::DatasetOffer offer_;
};

class RemoteTiles final : public ui::TileSource {
public:
    RemoteTiles(std::shared_ptr<ApiClient> client, QString datasetId, protocol::TileInfo info, const QString& cacheRoot, double density);
    void prepare(const Cancel& closed) override;
    QImage cached(const ui::TileId& tile) override;
    QImage load(const ui::TileId& tile, const Cancel& cancelled) override;
    void trim() override;
    int parallelLoads() const override { return 6; }  // 与一个服务器的最大连接数相同
    int retryMs() const override { return 5000; }

private:
    QString file(const ui::TileId& tile) const;
    void remember(const QString& file, const QImage& image);

    std::shared_ptr<ApiClient> client_;
    QString datasetId_;
    protocol::TileInfo info_;
    QString datasetDirectory_, directory_;  // 后者另含版本，更新后旧瓦片不再使用
    std::mutex lock_;
    QCache<QString, QImage> memory_{128 * 1024};
};

}  // namespace p1::remote
