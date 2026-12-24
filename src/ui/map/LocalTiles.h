#pragma once
// 由本地数据绘制瓦片：几何索引、绘制、内存与磁盘缓存。桌面程序和服务端共用。
#include "TileSource.h"

#include <QCache>
#include <QHash>
#include <QPointF>

#include <functional>
#include <mutex>
#include <optional>

namespace p1::data::detail { struct Db; }

namespace p1::ui {

// 目录名取决于数据内容、路径和修改时间；目录内再按样式和密度区分。
QString tileCacheDirectory(const app::ImportResult& dataset, const QString& cacheRoot);
// 绘制样式的版本；改变外观时递增，旧瓦片随之失效。
int tileStyleVersion();
// 目录中的瓦片（PNG 和 MVT）超过 limitBytes 时，删除最久未用的。
void trimTileCache(const QString& directory, qint64 limitBytes);

class LocalTiles final : public TileSource {
public:
    LocalTiles(app::ImportResult dataset, std::shared_ptr<const data::OsmxDataset> roads, const QString& cacheRoot,
               double density, int memoryMiB = 128);

    void prepare(const Cancel& closed) override;
    QImage cached(const TileId& tile) override;
    QImage load(const TileId& tile, const Cancel& cancelled) override;
    int roadCount(const QRectF& view) override;
    QVector<SceneLabel> sceneLabels(const QRectF& view, int z, const Cancel& cancelled) override;
    QVector<TileId> warmUp() const override;
    void trim() override;
    int parallelLoads() const override;

    // 服务端用：PNG 文件内容，必要时先绘制。须先 prepare()。
    QByteArray png(const TileId& tile, const Cancel& cancelled);
    // 瓦片范围内（含文字可能伸出的边距）是否有任何内容；没有内容的瓦片是纯底色。须先 prepare()。
    bool covers(const TileId& tile) const;
    // 服务端用：锚点在范围内、z 级可见的名称，最多 most 个。
    QVector<SceneLabel> labelsIn(const QRectF& area, int z, int most, const Cancel& cancelled);

private:
    QString key(const TileId& tile) const;
    void remember(const QString& key, const QImage& image);
    QVector<QPointF> labelPath(data::detail::Db& db, const AreaLabel& label);
    void buildIndex(const QString& path, const Cancel& closed);

    app::ImportResult entry_;
    std::shared_ptr<const data::OsmxDataset> roads_;
    QString directory_;
    bool ready_ = false;
    QRectF extent_;
    std::mutex cacheLock_;
    QCache<QString, QImage> memory_;
    std::mutex pathLock_;
    QHash<qint64, QVector<QPointF>> labelPaths_;  // road geometry of a label
};

}  // namespace p1::ui
