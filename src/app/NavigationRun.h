#pragma once
// 一次导航的过程：输入定位点，给出匹配位置、剩余距离、下一步、播报文字和重算后的路线。
//   · LocalNavigationRun：在本机完成（NavigationWorkflow 的匹配、偏航与重算 + 引导播报）；
//   · p1::remote::RemoteNavigationRun：交给服务端的导航会话完成。
// 由 MapDataSource::createNavigation() 创建。地图页（SimulatedDrive）不区分是哪一种；
// 服务端的每个会话用的也是 LocalNavigationRun，所以两种方式的判断和播报文字相同。
// 线程：与 NavigationWorkflow 同一线程。start() 内就可能发出 announcement()。
#include "app/guidance/GuidanceAnnouncer.h"
#include "contracts/LocationSource.h"
#include "contracts/NavigationTypes.h"
#include "ui/map/NavigationSimulation.h"

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QVector>

#include <cstdint>
#include <optional>

namespace p1::app {
class NavigationWorkflow;

struct NavigationActivity {
    bool preparing = false, rerouting = false, wrongWay = false, locationLost = false;
    bool offRoute = false;   // 最近一次匹配判定偏离（还不一定重算）
    QString matchProblem;    // 最近一次定位无法匹配的说明
    QString linkProblem;     // 与服务器的连接问题；本机导航总是为空
};

class NavigationRun : public QObject {
    Q_OBJECT
public:
    static constexpr double kArrivalM = 25.0;  // 与 4 号状态机的到达阈值一致

    using QObject::QObject;
    // 从 NavigationWorkflow 当前的路线开始。input 由调用方拥有和启动，须在 stop() 前一直有效。
    // 失败返回 false，原因见 error()。
    virtual bool start(contracts::LocationSource* input) = 0;
    // 同步停止，之后不再发出信号；可重复调用。析构等价于 stop()。
    virtual void stop() = 0;
    virtual void setPaused(bool paused);
    virtual NavigationActivity activity() const = 0;
    virtual const guidance::RouteGuidance& guidance() const;
    // 服务端会话的编号，用于文字指令；本机导航为空。
    virtual QString handle() const { return {}; }
    // 模拟车辆还没有开到终点时先不算到达。服务端只看匹配位置，不受它影响。
    void holdArrival(bool hold) { arrivalHeld_ = hold; }

    const QVector<QPointF>& route() const { return route_; }
    // 最近一次匹配后的位置及其到路线的距离；首次匹配前为空。
    const std::optional<QPointF>& matched() const { return matched_; }
    const std::optional<double>& distanceToRouteM() const { return distanceToRouteM_; }
    std::uint64_t matchedSeq() const { return matchedSeq_; }  // 该位置对应的定位点 PositionSample::seq
    const std::optional<contracts::NavigationSnapshot>& snapshot() const { return snapshot_; }
    bool arrived() const { return arrived_; }
    QString error() const { return error_; }

signals:
    void positionMatched();   // 新的匹配位置；在到达判断之前发出，可在其中调用 holdArrival()
    void changed();
    void routeReplaced();     // 重算后换了路线，见 route()
    void announcement(const QString& text, bool urgent);
    void reachedDestination();
    void interrupted(const QString& reason);  // 用户的其他操作结束了导航（换端点、重新规划、换地图）
    void failed(const QString& reason);       // 导航无法开始或继续；需要告诉用户

protected:
    QVector<QPointF> route_;
    std::optional<QPointF> matched_;
    std::optional<double> distanceToRouteM_;
    std::optional<contracts::NavigationSnapshot> snapshot_;
    std::uint64_t matchedSeq_ = 0;
    bool arrived_ = false, paused_ = false, arrivalHeld_ = false;
    QString error_;
};

class LocalNavigationRun final : public NavigationRun {
    Q_OBJECT
public:
    explicit LocalNavigationRun(NavigationWorkflow* flow, QObject* parent = nullptr);
    ~LocalNavigationRun() override;

    bool start(contracts::LocationSource* input) override { return begin(input, false); }
    // rerouted：接着之前的导航换了路线，播报“已为您重新规划路线”而不是“开始导航”。
    bool begin(contracts::LocationSource* input, bool rerouted);
    void stop() override;
    NavigationActivity activity() const override;
    const guidance::RouteGuidance& guidance() const override { return announcer_.plan(); }
    // 已经确认偏航，还没有换路线或回到原路线。
    bool deviating() const { return deviating_; }

private:
    bool ours() const;
    void onFlowChanged();
    void onMatch();
    void onDeviation();
    void adopt(const QVector<QPointF>& route);
    void arrive();
    void resetGuidance(bool rerouted);
    void say(const QVector<guidance::Announcement>& items);

    QPointer<NavigationWorkflow> flow_;  // 由别处拥有，可能先被销毁
    QPointer<contracts::LocationSource> input_;
    ui::NavigationSimulation progress_;  // 只用来换算沿线里程，不自己前进
    guidance::GuidanceAnnouncer announcer_;
    std::optional<contracts::PositionSample> fix_;
    std::uint64_t session_ = 0;
    bool running_ = false, haveMatch_ = false, deviating_ = false;
};

}  // namespace p1::app
