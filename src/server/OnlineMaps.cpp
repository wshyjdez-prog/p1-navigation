#include "server/OnlineMaps.h"

#include "contracts/ImportedDataset.h"
#include "data/import/PoiSearch.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QRegularExpression>

namespace p1::server {

QString OnlineMap::revisionOf(const contracts::OfflinePackageInfo& info) {
    return QStringLiteral("%1-%2").arg(info.files.first().sha256.left(12)).arg(ui::tileStyleVersion());
}

OnlineMap::OnlineMap(DatasetCatalog::Entry entry, const QString& cacheRoot)
    : entry_(std::move(entry)), dataset_(data::ImportedDataset(entry_.path).summary()), revision_(revisionOf(entry_.info)),
      cacheDirectory_(ui::tileCacheDirectory(dataset_, cacheRoot)) {
    // 每种边长各自的内存缓存很小：接口直接返回磁盘上的 PNG 文件。
    for (std::size_t i = 0; i < tiles_.size(); ++i)
        tiles_[i] = std::make_unique<ui::LocalTiles>(dataset_, nullptr, cacheRoot, kTileSizes[i] / double(ui::kTilePixels), 8);
}

OnlineMap::~OnlineMap() {
    if (obsolete_) QDir(cacheDirectory_).removeRecursively();
}

ui::LocalTiles& OnlineMap::tiles(int size) {
    for (std::size_t i = 0; i < tiles_.size(); ++i) if (kTileSizes[i] == size) return *tiles_[i];
    return *tiles_[0];
}

void OnlineMap::prepare() {
    for (auto& tiles : tiles_) tiles->prepare(closed_);
    // 地点名称索引在第一次搜索时建立，提前做掉，不让第一个用户等待。
    data::searchNearestPois(dataset_.cachePath, QStringLiteral("站"), entry_.info.centerLat, entry_.info.centerLon, 1, nullptr, closed_);
    state_ = State::Ready;
}

OnlineMaps::OnlineMaps(DatasetCatalog& catalog, QString cacheRoot, std::function<void(const QString&)> log)
    : catalog_(catalog), cacheRoot_(std::move(cacheRoot)), log_(std::move(log)), worker_([this] { work(); }) {}

OnlineMaps::~OnlineMaps() { stop(); }

void OnlineMaps::stop() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        if (current_) *current_->closed_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void OnlineMaps::refresh() {
    const auto snapshot = catalog_.datasets();
    const std::lock_guard<std::mutex> lock(mutex_);
    QHash<QString, std::shared_ptr<OnlineMap>> next;
    for (const auto& entry : *snapshot) {
        const auto old = maps_.value(entry.info.id);
        if (old && old->entry_.inode == entry.inode && old->entry_.modifiedNs == entry.modifiedNs && old->entry_.device == entry.device) {
            next.insert(entry.info.id, old);
            continue;
        }
        try {
            auto map = std::make_shared<OnlineMap>(entry, cacheRoot_);
            next.insert(entry.info.id, map);
            queue_.push_back(map);
        } catch (const std::exception& e) {
            if (log_) log_(QStringLiteral("数据集 %1 无法打开：%2").arg(entry.info.id, QString::fromUtf8(e.what())));
        }
    }
    for (auto it = maps_.cbegin(); it != maps_.cend(); ++it)
        if (next.value(it.key()) != it.value()) { it.value()->obsolete_ = true; *it.value()->closed_ = true; }
    maps_ = next;
    wake_.notify_all();
}

void OnlineMaps::pruneCache() {
    static const QRegularExpression name(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    const std::lock_guard<std::mutex> lock(mutex_);
    QStringList used;
    for (const auto& map : std::as_const(maps_)) used.append(QFileInfo(map->cacheDirectory_).fileName());
    for (const auto& entry : QDir(cacheRoot_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
        if (name.match(entry.fileName()).hasMatch() && !used.contains(entry.fileName())) QDir(entry.absoluteFilePath()).removeRecursively();
}

std::shared_ptr<OnlineMap> OnlineMaps::find(const QString& id) {
    refresh();
    const std::lock_guard<std::mutex> lock(mutex_);
    return maps_.value(id);
}

void OnlineMaps::work() {
    for (;;) {
        std::shared_ptr<OnlineMap> map;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            map = queue_.front();
            queue_.pop_front();
            current_ = map;
        }
        QElapsedTimer clock;
        clock.start();
        QString result;
        try {
            map->prepare();
            result = QStringLiteral("数据集 %1 已可在线使用，准备用时 %2 毫秒").arg(map->info().id).arg(clock.elapsed());
        } catch (const std::exception& e) {
            if (!*map->closed_) {
                map->state_ = OnlineMap::State::Failed;
                result = QStringLiteral("数据集 %1 的底图准备失败：%2").arg(map->info().id, QString::fromUtf8(e.what()));
            }
        }
        if (!result.isEmpty() && log_) log_(result);
        const std::lock_guard<std::mutex> lock(mutex_);
        current_.reset();
    }
}

}  // namespace p1::server
