#pragma once
// 服务端正在提供的地图：每个数据集版本一份，后台准备底图索引和地点索引，准备好后供接口使用。
// 3D 建筑索引较慢，等所有地图的底图都准备好以后再做。
// 数据集更新后换成新的一份，旧的在最后一个请求结束后连同瓦片缓存一起删除。
#include "app/ImportTypes.h"
#include "server/DatasetCatalog.h"
#include "ui/map/BuildingIndex.h"
#include "ui/map/LocalTiles.h"

#include <QString>

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace p1::server {

class OnlineMap {
public:
    static constexpr std::array<int, 3> kTileSizes{256, 384, 512};
    enum class State { Preparing, Ready, Failed };

    OnlineMap(DatasetCatalog::Entry entry, const QString& cacheRoot);
    ~OnlineMap();

    static QString revisionOf(const contracts::OfflinePackageInfo& info);
    static QString vectorRevisionOf(const contracts::OfflinePackageInfo& info);

    const contracts::OfflinePackageInfo& info() const { return entry_.info; }
    const app::ImportResult& dataset() const { return dataset_; }
    const QString& revision() const { return revision_; }
    State state() const { return state_; }
    // size 必须是 kTileSizes 之一；只在 Ready 后使用。
    ui::LocalTiles& tiles(int size);
    State buildings() const { return buildingState_; }
    // 矢量瓦片的内容；底图须已 Ready，kMaxVectorZoom 级还要求 buildings() 为 Ready。
    QByteArray vectorTile(int z, int x, int y, const std::shared_ptr<std::atomic_bool>& cancelled);

private:
    friend class OnlineMaps;
    void prepare();
    void prepareBuildings();

    DatasetCatalog::Entry entry_;
    app::ImportResult dataset_;
    QString revision_, cacheDirectory_;
    std::array<std::unique_ptr<ui::LocalTiles>, kTileSizes.size()> tiles_;
    ui::LocalBuildings buildings_;
    std::shared_ptr<std::atomic_bool> closed_ = std::make_shared<std::atomic_bool>(false);
    std::atomic<State> state_{State::Preparing}, buildingState_{State::Preparing};
    std::atomic_bool obsolete_{false};
};

class OnlineMaps {
public:
    OnlineMaps(DatasetCatalog& catalog, QString cacheRoot, std::function<void(const QString&)> log);
    ~OnlineMaps();
    // 当前列表中的地图；第一次见到时开始准备。没有时返回空。工作线程调用。
    std::shared_ptr<OnlineMap> find(const QString& id);
    // 与目录同步：开始准备新的，放弃已删除或已更新的。
    void refresh();
    // 删除不再对应任何地图的瓦片缓存（例如服务停止期间更新过数据）；启动时在 refresh() 之后调用。
    void pruneCache();
    void stop();

private:
    void work();

    DatasetCatalog& catalog_;
    QString cacheRoot_;
    std::function<void(const QString&)> log_;
    std::mutex mutex_;
    std::condition_variable wake_;
    QHash<QString, std::shared_ptr<OnlineMap>> maps_;
    std::deque<std::shared_ptr<OnlineMap>> queue_, buildingQueue_;  // 先做完前者
    std::vector<std::shared_ptr<OnlineMap>> retired_;  // 已被取代的；由后台线程释放，缓存可能有几万个文件
    std::shared_ptr<OnlineMap> current_;
    bool stopping_ = false;
    std::thread worker_;
};

}  // namespace p1::server
