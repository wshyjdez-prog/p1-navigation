#pragma once
// 地图页的统一数据来源：本地数据文件（LocalMapSource）或地图服务器（p1::remote::RemoteMapSource）。
// 打开地图时选定一种；界面只看 MapInfo 里支持哪些功能，不判断数据来自哪里。
//
// 除 info()、openTiles() 和 createNavigation() 外都可能耗时，必须在工作线程调用；对象不可变，可被多个线程同时使用。
// cancelled 置位后尽快抛出异常；失败抛出 std::runtime_error，what() 可直接显示。
#include "app/ImportTypes.h"
#include "app/RoutingProfile.h"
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
namespace p1::ui { class BuildingSource; class TileSource; }

namespace p1::app {
namespace guidance { struct RouteGuidance; }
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
    QVector<RouteMode> routeModes{RouteMode::General, RouteMode::Driving, RouteMode::Fastest, RouteMode::FewerSignals};
    QString routeModeLimitation; // 缺少某种路线的原因
    RouteMode usable(RouteMode mode) const; // 不支持时改用最接近的一种
    bool navigation = true;
    bool trackMatching = true;
    bool routeAlgorithms = true;
    bool buildings3d = true;
    QString buildings3dLimitation; // 不能显示 3D 建筑的原因
    QString buildings3dAttribution; // 显示 3D 建筑时另外注明的来源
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
    // 离 origin 最近的地点名称（简体、互不相同），用作语音识别的词表。
    virtual QStringList placeNames(QPointF origin, int limit, const Cancel& cancelled) const = 0;
    // 理解一句话（识别给出的各个候选），给出回答和要执行的操作；不查收藏，也不执行。
    virtual protocol::VoiceReply understand(const QStringList& heard, const VoiceSituation& situation, const Cancel& cancelled) const = 0;
    // 只创建对象，不读取数据，可在界面线程调用。density：瓦片边长 = 256 × density。
    virtual std::shared_ptr<ui::TileSource> openTiles(const QString& cacheRoot, double density) const = 0;
    // 同上，3D 建筑的来源；info().buildings3d 为 false 时返回空。
    virtual std::shared_ptr<ui::BuildingSource> openBuildings(const QString& cacheRoot) const = 0;
    // 规划结果的道路、车道和机动点，用于比较路线；工作线程调用。
    virtual guidance::RouteGuidance describe(const WorkflowResult& route) const;
    // 沿 flow 当前路线的一次导航；flow 须比它活得久。与 flow 在同一线程调用。
    virtual std::unique_ptr<NavigationRun> createNavigation(NavigationWorkflow* flow) const = 0;
    // 本地数据才有。
    struct LocalData { ImportResult dataset; std::shared_ptr<const data::OsmxDataset> roads; };
    virtual std::optional<LocalData> localData() const { return std::nullopt; }

protected:
    MapInfo info_;
};

// 本机导入或下载的数据。network 是打开地图时加载的工作区域（OSMX 为整个路网）。
class LocalMapSource final : public MapDataSource {
public:
    // trafficSignals：数据里有红绿灯（hasTrafficSignals()）。
    LocalMapSource(ImportResult dataset, std::shared_ptr<const RoadNetwork> network, bool trafficSignals);
    WorkflowResult planRoute(const RoutePlanRequest& request, const Cancel& cancelled) const override;
    QVector<data::PoiHit> searchPlaces(const QString& text, QPointF origin, int limit, const Cancel& cancelled) const override;
    QStringList placeNames(QPointF origin, int limit, const Cancel& cancelled) const override;
    protocol::VoiceReply understand(const QStringList& heard, const VoiceSituation& situation, const Cancel& cancelled) const override;
    std::shared_ptr<ui::TileSource> openTiles(const QString& cacheRoot, double density) const override;
    std::shared_ptr<ui::BuildingSource> openBuildings(const QString& cacheRoot) const override;
    std::unique_ptr<NavigationRun> createNavigation(NavigationWorkflow* flow) const override;
    std::optional<LocalData> localData() const override;

private:
    ImportResult dataset_;
    std::shared_ptr<const RoadNetwork> network_;
};

}  // namespace p1::app
