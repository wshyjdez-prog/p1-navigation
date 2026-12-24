#pragma once
// 在线导航会话（docs/server-api.md 第 7 节）。
//   · 每个会话有自己的线程（Qt 事件循环）和一套 NavigationWorkflow + LocalNavigationRun，
//     与桌面程序离线导航是同一份代码；会话之间只共享只读的路网。
//   · 会话把状态和事件写到各自带锁的“公告板”；读取快照、等待事件都不占用会话线程。
//   · 定位只留在会话内存中，会话结束即清除，不写日志。
// 公开函数可在任意工作线程调用；失败抛出 ApiProblem，cancelled 置位后尽快抛出异常。
#include "protocol/Protocol.h"
#include "server/PlannedRoutes.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

namespace p1::server {

struct SessionLimits {
    int maxSessions = 8;
    int idleMs = 5 * 60 * 1000;         // 这么久没有任何请求就结束
    int pausedIdleMs = 30 * 60 * 1000;  // 暂停中的会话
    int arrivedMs = 60 * 1000;          // 到达后保留一会儿，让客户端取走最后的事件
};

struct NavigationSession;

class NavigationSessions {
public:
    using Cancel = std::shared_ptr<std::atomic_bool>;
    // 规划一条路线；失败抛出 ApiProblem。会在会话自己的工作线程里调用。
    using Planner = std::function<std::shared_ptr<const PlannedRoute>(const protocol::RouteQuery&, const Cancel&)>;

    NavigationSessions(SessionLimits limits, Planner planner);
    ~NavigationSessions();

    // 得到要导航的路线后创建会话。clientRequestId 相同的重复请求返回同一个会话。
    // withRoute：快照中附上路线。
    protocol::NavigationState create(const QString& clientRequestId, const std::function<std::shared_ptr<const PlannedRoute>()>& route,
                                     bool withRoute, const Cancel& cancelled);
    protocol::LocationReceipt upload(const QString& id, const protocol::LocationUpload& locations);
    // knownRevision：客户端已有的路线版本，不同时附上新路线；0 表示不需要路线。
    // 等到第 positionSequence 个定位点匹配完，或过了 waitMs；0 表示不等待。
    protocol::NavigationState snapshot(const QString& id, int knownRevision, qint64 positionSequence, int waitMs, const Cancel& cancelled);
    // 没有新事件时最多等 waitMs。同一会话只保留最新的一个等待者，之前的立即返回。
    protocol::NavigationNotices events(const QString& id, qint64 after, int waitMs, const Cancel& cancelled);
    protocol::NavigationActionResult act(const QString& id, const protocol::NavigationAction& action, const Cancel& cancelled);

    // 最近规划的路线，供 create() 使用；过期后由清理线程释放。
    PlannedRoutes& routes() { return routes_; }
    int active();
    // 结束所有会话并等待其线程；可重复调用。
    void stop();

private:
    std::shared_ptr<NavigationSession> find(const QString& id);
    void clean();

    const SessionLimits limits_;
    const Planner planner_;
    PlannedRoutes routes_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::map<QString, std::shared_ptr<NavigationSession>> entries_;  // 含刚结束的会话，用来回答“已结束”
    std::set<QString> creating_;                         // 正在创建的 clientRequestId
    int starting_ = 0;
    bool stopping_ = false;
    std::thread cleaner_;
};

}  // namespace p1::server
