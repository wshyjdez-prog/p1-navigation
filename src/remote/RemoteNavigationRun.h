#pragma once
// 在线地图上的一次导航：定位点上传给 p1-map-server 的导航会话，匹配、偏航、重算和播报文字
// 都由服务端给出，这里只负责传输、断线重连和把结果交给界面。
//   · 位置线程：创建会话 → 上传定位 → 取回匹配后的快照（换了路线时一并取回）；
//   · 事件线程：长轮询事件，播报按事件序号去重，过期的不再播报。
// 网络请求都在这两个线程，界面线程只收结果。断线时按 1/2/4/5 秒重试，会话在服务端保留 5 分钟。
#include "app/NavigationRun.h"
#include "protocol/NavigationProtocol.h"
#include "remote/ApiClient.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace p1::remote {

// 服务端给出的机动点、限速、道路与车道，换算成与本机规划相同的结构。
app::guidance::RouteGuidance guidanceOf(const protocol::RouteResult& route);

class RemoteNavigationRun final : public app::NavigationRun {
    Q_OBJECT
public:
    RemoteNavigationRun(std::shared_ptr<ApiClient> client, QString datasetId, app::NavigationWorkflow* flow);
    ~RemoteNavigationRun() override;

    // 只检查路线；会话在后台创建，失败时发出 failed()。
    bool start(contracts::LocationSource* input) override;
    void stop() override;
    void setPaused(bool paused) override;
    app::NavigationActivity activity() const override;
    // 由服务端给出的路线换算，见 guidanceOf()。
    const app::guidance::RouteGuidance& guidance() const override { return guidance_; }
    QString handle() const override { return running_ && !arrived_ ? state_.sessionId : QString(); }

private:
    using Cancel = ApiClient::Cancel;
    // 两个网络线程与界面线程共用，由 lock 保护。
    struct Shared {
        std::mutex lock;
        std::condition_variable wake;
        QString session;
        std::deque<protocol::LocationSample> samples;
        bool simulated = false, refresh = false;
        std::optional<bool> pause;          // 还没有告诉服务端的暂停状态
        int routeRevision = 0;
    };

    bool ours() const;
    void onFix(const contracts::PositionSample& fix);
    void positionLoop();
    void eventLoop();
    bool openSession();                     // 位置线程；返回 false 表示已停止或已报告失败
    protocol::NavigationState fetchState(qint64 sequence, int waitMs);
    // 在界面线程执行；本次导航已停止则丢弃。
    void deliver(std::function<void()> f);
    void setLink(const QString& problem);   // 网络线程
    // 处理一次失败：会话已不存在则结束并返回 false，否则稍等后返回 true。
    bool recover(const RemoteError& error, int* failures);
    bool pauseFor(int ms);                  // 可被 stop() 打断；返回 false 表示已停止
    void apply(protocol::NavigationState state);
    void apply(const QVector<protocol::NavigationNotice>& events);
    void fail(const QString& reason);
    void closeSession();                    // 停止网络线程，并在后台通知服务端结束会话

    const std::shared_ptr<ApiClient> client_;
    const QString datasetId_;
    QPointer<app::NavigationWorkflow> flow_;
    QPointer<contracts::LocationSource> input_;
    protocol::NavigationStart request_;
    protocol::RouteQuery query_;            // routeId 过期时改用起终点
    std::uint64_t session_ = 0;
    bool running_ = false;
    protocol::NavigationState state_;
    app::guidance::RouteGuidance guidance_;
    QString link_;
    qint64 nextSequence_ = 0, lastTimestampMs_ = 0, spoken_ = 0;

    Cancel cancelled_;
    Shared shared_;
    std::thread positions_, events_;
};

}  // namespace p1::remote
