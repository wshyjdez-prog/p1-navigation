#include "app/NavigationRun.h"

#include "app/NavigationWorkflow.h"
#include "app/guidance/RouteGuidance.h"

#include <algorithm>

namespace p1::app {

void NavigationRun::setPaused(bool paused) {
    paused_ = paused;
    if (snapshot_) snapshot_->paused = paused;
}

const guidance::RouteGuidance& NavigationRun::guidance() const {
    static const guidance::RouteGuidance none;
    return none;
}

LocalNavigationRun::LocalNavigationRun(NavigationWorkflow* flow, QObject* parent) : NavigationRun(parent), flow_(flow) {
    connect(flow_, &NavigationWorkflow::changed, this, &LocalNavigationRun::onFlowChanged);
    connect(flow_, &NavigationWorkflow::navigationMatchUpdated, this, &LocalNavigationRun::onMatch);
    connect(flow_, &NavigationWorkflow::navigationPositionUpdated, this, &LocalNavigationRun::onMatch);
    connect(flow_, &NavigationWorkflow::navigationRerouteRequested, this, &LocalNavigationRun::onDeviation);
}

LocalNavigationRun::~LocalNavigationRun() { stop(); }

bool LocalNavigationRun::ours() const {
    if (!flow_) return false;
    const auto& live = flow_->liveNavigation();
    return live.active && live.sessionId == session_;
}

bool LocalNavigationRun::begin(contracts::LocationSource* input, bool rerouted) {
    stop();
    error_.clear();
    if (!flow_ || !input) return false;
    if (flow_->busy() || !flow_->state().network || flow_->state().route.size() < 2) {
        error_ = QStringLiteral("请先加载地图并计算路线");
        return false;
    }
    route_ = flow_->state().route;
    if (!progress_.setRoute(route_)) {
        error_ = QStringLiteral("路线无效，无法导航");
        return false;
    }
    progress_.start();
    if (!flow_->startNavigation(input)) {
        error_ = QStringLiteral("无法开始连续导航（地图匹配）：") + flow_->status();
        progress_.stop();
        return false;
    }
    input_ = input;
    connect(input, &contracts::LocationSource::positionUpdated, this, [this](const contracts::PositionSample& fix) {
        if (running_ && !arrived_ && input_ && fix.sessionId == input_->sessionId()) fix_ = fix;
    });
    session_ = flow_->liveNavigation().sessionId;
    arrived_ = haveMatch_ = deviating_ = false;
    running_ = true;
    resetGuidance(rerouted);
    say(announcer_.update(0.0));  // “开始导航，全程 X …” right away; later prompts follow the matched position
    return running_;
}

void LocalNavigationRun::stop() {
    const bool wasOurs = running_ && ours();
    running_ = false;  // the workflow's "stopped" update must not re-enter onFlowChanged()
    if (input_) disconnect(input_, nullptr, this, nullptr);
    if (wasOurs) flow_->stopNavigation();
    input_ = nullptr;
    fix_.reset();
    snapshot_.reset();
    matched_.reset();
    distanceToRouteM_.reset();
    arrived_ = paused_ = arrivalHeld_ = haveMatch_ = deviating_ = false;
    announcer_.clear();
    progress_.stop();
}

NavigationActivity LocalNavigationRun::activity() const {
    NavigationActivity a;
    if (!flow_ || !running_ || arrived_) return a;
    const auto& live = flow_->liveNavigation();
    a.preparing = live.preparing;
    a.rerouting = live.rerouting;
    a.wrongWay = live.wrongWay;
    a.locationLost = live.locationLost;
    a.offRoute = live.offRoute;
    using algorithms::FmmStatus;
    if (live.matchStatus && *live.matchStatus != FmmStatus::Matched && *live.matchStatus != FmmStatus::WaitingForPoints)
        a.matchProblem = flow_->status();
    return a;
}

void LocalNavigationRun::onDeviation() {
    // Once per off-route episode: a rejected attempt is retried by the workflow without a new prompt.
    if (!running_ || arrived_ || !ours() || deviating_) return;
    deviating_ = true;
    say({{QStringLiteral("您已偏离路线，正在重新规划"), true}});
}

void LocalNavigationRun::onMatch() {
    if (!running_ || arrived_ || !ours()) return;
    const auto& live = flow_->liveNavigation();
    // The newest matched position, also when its fix was superseded by a newer one while
    // matching was running (see LiveNavigationState::displayMatch).
    const auto& match = live.displayMatch;
    if (!match || !match->matched || match->matched->crs != contracts::CoordinateSystem::WGS84) return;
    if (haveMatch_ && match->locationSeq <= matchedSeq_) return;
    haveMatch_ = true;
    matchedSeq_ = match->locationSeq;
    matched_ = QPointF(match->matched->longitudeDeg, match->matched->latitudeDeg);
    distanceToRouteM_ = match->distanceToRouteM;
    if (distanceToRouteM_ && !live.offRoute) deviating_ = false;  // back on the route
    // Progress, guidance and remaining distance at the matched position. The
    // end of the route is reserved for the arrival rule below.
    if (const auto hit = progress_.nearestOnRoute(*matched_))
        progress_.seekTo(std::min(hit->travelledM, std::max(0.0, progress_.totalM() - 0.05)));
    const bool real = input_ && input_->kind() == contracts::SourceKind::Real;
    snapshot_ = progress_.snapshot();
    if (snapshot_ && snapshot_->currentPosition) {
        auto& position = *snapshot_->currentPosition;
        position.coordinate = *match->matched;
        position.speedMps = fix_ ? fix_->speedMps : std::nullopt;
        if (!position.speedMps && !real) position.speedMps = 0.0;  // held by the mouse or waiting off the route
        position.horizontalAccuracyM = fix_ ? fix_->horizontalAccuracyM : std::nullopt;
        snapshot_->paused = paused_;
        snapshot_->source = real ? contracts::SourceKind::Real : contracts::SourceKind::Mock;
    }
    const double along = progress_.travelledM();
    if (snapshot_) {
        snapshot_->guidance = announcer_.instruction(along);
        snapshot_->guidanceIndex = snapshot_->guidance->index;
    }
    if (snapshot_)
        if (const auto seconds = guidance::remainingSeconds(announcer_.plan(), along)) snapshot_->remainingDurationSec = seconds;
    say(announcer_.update(along));
    if (!running_) return;
    emit positionMatched();
    if (!running_) return;
    if (!arrivalHeld_ && progress_.remainingM() <= kArrivalM + 0.05) return arrive();
    emit changed();
}

void LocalNavigationRun::arrive() {
    arrived_ = true;
    const bool real = input_ && input_->kind() == contracts::SourceKind::Real;
    const auto at = snapshot_ && snapshot_->currentPosition ? std::optional(snapshot_->currentPosition->coordinate) : std::nullopt;
    progress_.seekTo(progress_.totalM());
    snapshot_ = progress_.snapshot();
    if (snapshot_ && snapshot_->currentPosition) {
        if (at) snapshot_->currentPosition->coordinate = *at;
        snapshot_->currentPosition->speedMps = 0.0;
        snapshot_->source = real ? contracts::SourceKind::Real : contracts::SourceKind::Mock;
    }
    if (snapshot_) snapshot_->guidance = announcer_.instruction(announcer_.plan().totalM);
    say(announcer_.arrived());
    if (running_ && ours()) flow_->stopNavigation();
    if (!running_) return;
    emit reachedDestination();
    if (running_) emit changed();
}

void LocalNavigationRun::resetGuidance(bool rerouted) {
    const auto network = flow_->state().network;
    const auto mode = flow_->state().routeMode;
    announcer_.reset(guidance::buildRouteGuidance(network.get(), route_, mode), isDriving(mode), rerouted);
}

void LocalNavigationRun::say(const QVector<guidance::Announcement>& items) {
    for (const auto& item : items) emit announcement(item.text, item.urgent);
}

void LocalNavigationRun::onFlowChanged() {
    if (!flow_ || !running_ || arrived_) return;
    if (!ours()) {
        // Stopped elsewhere (algorithm page, new plan, endpoint change).
        running_ = false;
        emit interrupted(QStringLiteral("连续导航已停止：") + flow_->status());
        return;
    }
    const auto route = flow_->state().route;
    if (route.size() >= 2 && route != route_) adopt(route);
    if (running_) emit changed();
}

void LocalNavigationRun::adopt(const QVector<QPointF>& route) {
    if (!progress_.setRoute(route)) {
        stop();
        emit failed(QStringLiteral("重算路线无效"));
        return;
    }
    route_ = route;
    progress_.start();
    resetGuidance(true);
    deviating_ = false;
    emit routeReplaced();
}

}  // namespace p1::app
