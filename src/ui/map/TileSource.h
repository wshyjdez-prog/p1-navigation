#pragma once
// 底图瓦片的来源：本地数据（LocalTiles）或地图服务器（p1::remote::RemoteTiles）。
// TilePyramid 负责按视野挑选、拼接和发布，两种来源完全共用。
//
// 除构造外都在工作线程调用；load() 会被多个线程同时调用。失败抛出 std::runtime_error。
#include "SceneLabels.h"
#include "app/ImportTypes.h"

#include <QImage>
#include <QPoint>
#include <QRectF>
#include <QVector>

#include <atomic>
#include <memory>

namespace p1::data { class OsmxDataset; }

namespace p1::ui {

// XYZ 瓦片（Web Mercator，y 自上而下）。names=false：不含文字，倾斜视图使用。
struct TileId { int z = 0, x = 0, y = 0; bool dark = false, names = true; };

inline constexpr int kTilePixels = 256;              // 逻辑边长；实际边长 = 256 × density
inline constexpr int kMinTileZoom = 0, kMaxTileZoom = 18;
inline constexpr double kTileWorldMetres = 40075016.68557849;
// 瓦片在 Web Mercator 米坐标中的范围（top < bottom，与 mapProject() 一致）。
QRectF tileRect(int z, int x, int y);
// 包含 mapProject() 坐标 p 的瓦片（x, y）；超出范围时取最近的。
QPoint tileAt(QPointF p, int z);

class TileSource {
public:
    using Cancel = std::shared_ptr<std::atomic_bool>;
    explicit TileSource(double density) : density_(density) {}
    virtual ~TileSource() = default;
    double density() const { return density_; }
    int pixelSize() const { return qRound(kTilePixels * density_); }

    // 第一次使用前的准备（例如建立几何索引），可能需要几秒；可重复调用。
    virtual void prepare(const Cancel& closed) = 0;
    // 已有的瓦片；没有时返回空图。只允许很快的操作。
    virtual QImage cached(const TileId& tile) = 0;
    // 生成或下载，并保存供 cached() 使用。
    virtual QImage load(const TileId& tile, const Cancel& cancelled) = 0;
    // 视野内的道路数，用于“当前范围没有道路”的提示；-1 表示不知道。
    virtual int roadCount(const QRectF& view) { Q_UNUSED(view); return -1; }
    // 倾斜视图中单独排布的文字。
    virtual QVector<SceneLabel> sceneLabels(const QRectF& view, int z, const Cancel& cancelled) { Q_UNUSED(view); Q_UNUSED(z); Q_UNUSED(cancelled); return {}; }
    // 空闲时预先生成的瓦片。
    virtual QVector<TileId> warmUp() const { return {}; }
    // 磁盘缓存超出上限时删除最久未用的。
    virtual void trim() {}
    // 同时执行 load() 的线程数。
    virtual int parallelLoads() const = 0;
    // 大于 0：load() 失败后隔这么久自动再试（网络来源）。
    virtual int retryMs() const { return 0; }

private:
    double density_;
};

// 本地数据的瓦片。roads 只有 OSMX 数据需要。
std::shared_ptr<TileSource> openLocalTiles(const app::ImportResult& dataset, std::shared_ptr<const data::OsmxDataset> roads,
                                           const QString& cacheRoot, double density);

}  // namespace p1::ui
