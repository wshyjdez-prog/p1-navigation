#pragma once
// 最近规划好的路线（含路网），凭 routeId 开始导航时直接使用，不必重新计算。
// 只在内存中保留 10 分钟；数量或路网总量超出上限时先丢弃最早的。线程安全。
#include "app/RoutePlanning.h"
#include "app/guidance/RouteGuidance.h"
#include "protocol/Protocol.h"

#include <QString>

#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace p1::server {

// 返回给客户端的错误；message 可直接显示，不含内部细节。
class ApiProblem final : public std::runtime_error {
public:
    ApiProblem(protocol::ErrorCode code, const QString& message) : std::runtime_error(message.toStdString()), code(code) {}
    QString message() const { return QString::fromUtf8(what()); }
    const protocol::ErrorCode code;
};

struct PlannedRoute {
    QString datasetId, revision;         // revision 用于判断地图是否已经更新
    int datasetVersionCode = 0;
    app::WorkflowResult result;
    protocol::RouteResult description;   // 接口第 6 节的内容，不含 routeId
};

protocol::RouteResult describeRoute(const QString& datasetId, int versionCode, const app::WorkflowResult& route,
                                    const app::guidance::RouteGuidance& guidance);
// 不可猜测的编号：前缀 + 128 位系统随机数。
QString newOpaqueId(const char* prefix);

class PlannedRoutes {
public:
    static constexpr qint64 kLifetimeMs = 10 * 60 * 1000;
    static constexpr std::size_t kMaxRoutes = 64;
    static constexpr qint64 kMaxEdges = 1500000;   // 所有保留的路网合计

    QString add(std::shared_ptr<const PlannedRoute> route, qint64* expiresAtMs);
    std::shared_ptr<const PlannedRoute> find(const QString& id);  // 过期或不存在时为空
    // 为同样的起终点规划过、且没有扩大过范围的路网：换一种路线模式时结果相同，不必再读一次。
    std::optional<app::RoutePlanRequest::Known> roadsBetween(const QString& datasetId, const QString& revision, QPointF start, QPointF end);
    void prune();                                                 // 释放过期的路线

private:
    struct Item { QString id; qint64 expiresAtMs; std::shared_ptr<const PlannedRoute> route; };
    qint64 edgesLocked() const;  // 几条路线共用的路网只算一次
    void pruneLocked(qint64 now);
    std::mutex mutex_;
    std::deque<Item> items_;
};

}  // namespace p1::server
