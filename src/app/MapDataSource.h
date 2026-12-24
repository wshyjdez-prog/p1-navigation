#pragma once
// 地图页的统一数据来源：本地数据文件（LocalMapSource）或地图服务器（p1::remote::RemoteMapSource）。
// 打开地图时选定一种；界面只看 MapInfo 里支持哪些功能，不判断数据来自哪里。
//
// 除 info()、openTiles() 和 createNavigation() 外都可能耗时，必须在工作线程调用；对象不可变，可被多个线程同时使用。
// cancelled 置位后尽快抛出异常；失败抛出 std::runtime_error，what() 可直接显示。
#include "app/ImportTypes.h"
#include "app/voice/VoiceInterpreter.h"
#include "data/import/PoiSearch.h"
#include "data/osmx/OsmxTypes.h"

#include <QPointF>
#include <QString>
#include <QVector>

#include <atomic>
#include <memory>
#include <optional>

namespace p1::data { class OsmxDataset; }
namespace p1::ui { class TileSource; }

namespace p1::app {
class NavigationRun;
class NavigationWorkflow;
struct RoadNetwork;
struct WorkflowResult;
struct RoutePlanRequest;

struct MapInfo {
    QString name;               // 显示名称
    QString version;            // 内容标识，变化时重绘
    data::OsmxBounds initialView;
    QString attribution;        // 画在地图左下角
    // 支持的功能；不支持时 limitation 说明原因，用于按钮提示。
    bool navigation = true;
    bool trackMatching = true;
    bool routeAlgorithms = true;
    bool buildings3d = true;
    bool places = true;         // 兴趣点搜索
    QString limitation;
};

class MapDataSource {
public:
    using Cancel = std::shared_ptr<std::atomic_bool>;
    virtual ~MapDataSource() = default;

    const MapInfo& info() const { return info_; }
    virtual WorkflowResult planRoute(const RoutePlanRequest& request, const Cancel& cancelled) const = 0;
    // 名称包含 text 的兴趣点，由近到远，最多 limit 个。
    virtual QVector<data::PoiHit> searchPlaces(const QString& text, QPointF origin, int limit, const Cancel& cancelled) const = 0;
    // 理解一句话（识别后的文字），给出回答和要执行的操作；不查收藏，也不执行。
    virtual protocol::VoiceReply understand(const QString& text, const VoiceSituation& situation, const Cancel& cancelled) const = 0;
    // 只创建对象，不读取数据，可在界面线程调用。density：瓦片边长 = 256 × density。
    virtual std::shared_ptr<ui::TileSource> openTiles(const QString& cacheRoot, double density) const = 0;
    // 沿 flow 当前路线的一次导航；flow 须比它活得久。与 flow 在同一线程调用。
    virtual std::unique_ptr<NavigationRun> createNavigation(NavigationWorkflow* flow) const = 0;
    // 本地数据才有；3D 建筑等只能读本地文件的功能使用。
    struct LocalData { ImportResult dataset; std::shared_ptr<const data::OsmxDataset> roads; };
    virtual std::optional<LocalData> localData() const { return std::nullopt; }

protected:
    MapInfo info_;
};

// 本机导入或下载的数据。network 是打开地图时加载的工作区域（OSMX 为整个路网）。
class LocalMapSource final : public MapDataSource {
public:
    LocalMapSource(ImportResult dataset, std::shared_ptr<const RoadNetwork> network);
    WorkflowResult planRoute(const RoutePlanRequest& request, const Cancel& cancelled) const override;
    QVector<data::PoiHit> searchPlaces(const QString& text, QPointF origin, int limit, const Cancel& cancelled) const override;
    protocol::VoiceReply understand(const QString& text, const VoiceSituation& situation, const Cancel& cancelled) const override;
    std::shared_ptr<ui::TileSource> openTiles(const QString& cacheRoot, double density) const override;
    std::unique_ptr<NavigationRun> createNavigation(NavigationWorkflow* flow) const override;
    std::optional<LocalData> localData() const override;

private:
    ImportResult dataset_;
    std::shared_ptr<const RoadNetwork> network_;
};

}  // namespace p1::app
