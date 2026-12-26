#include "remote/RemoteNavigationRun.h"

#include "app/NavigationWorkflow.h"

#include <QCoreApplication>
#include <QThread>
#include <QThreadPool>
#include <QUuid>

#include <algorithm>

namespace p1::remote {
using protocol::NavigationState;
namespace {
constexpr int kQuickTimeoutMs = 8000, kCreateTimeoutMs = 65000, kEventWaitMs = 20000, kMatchWaitMs = 1500;  // docs/server-api.md 1.4 节
constexpr int kIdleRefreshMs = 5000;
constexpr qint64 kFreshMs = 5000;  // 断线期间更早的定位点不必补传
constexpr int kCreateAttempts = 4;

QString newRequestId(const char* prefix) { return QLatin1String(prefix) + QUuid::createUuid().toString(QUuid::WithoutBraces); }
[[noreturn]] void unreadable(const QString& problem) {
    throw RemoteError(contracts::StorageErrorCode::NetworkError, QStringLiteral("服务器返回的内容无法识别：") + problem);
}
}  // namespace

app::guidance::RouteGuidance guidanceOf(const protocol::RouteResult& route) {
    // 各顶点的里程按同样的算法重新计算；其余都用服务端的，本机没有路网。
    auto g = app::guidance::buildRouteGuidance(nullptr, route.polyline, app::RouteMode::General);
    g.maneuvers.clear();
    for (const auto& m : route.maneuvers) {
        const auto kind = protocol::maneuverKind(m.type);
        if (!app::guidance::maneuverAction(kind).isEmpty()) g.maneuvers.append({m.distanceFromStartMeters, kind, 0, m.roadName, m.polylineIndex});
    }
    for (const auto& s : route.speedLimits) g.speedLimits.append({s.fromMeters, s.toMeters, s.limitKmh, s.roadName});
    for (const auto& r : route.roads) g.roads.append({r.fromMeters, r.toMeters, r.name, r.lanes, r.turnLanes});
    return g;
}

RemoteNavigationRun::RemoteNavigationRun(std::shared_ptr<ApiClient> client, QString datasetId, app::NavigationWorkflow* flow)
    : client_(std::move(client)), datasetId_(std::move(datasetId)), flow_(flow) {
    connect(flow_, &app::NavigationWorkflow::changed, this, [this] {
        // 界面上换了端点、重新规划或换了地图：与本机导航一样停止。
        if (!running_ || arrived_ || ours()) return;
        const QString reason = QStringLiteral("在线导航已停止：") + flow_->status();
        stop();
        emit interrupted(reason);
    });
}

RemoteNavigationRun::~RemoteNavigationRun() { stop(); }

bool RemoteNavigationRun::ours() const {
    if (!flow_) return false;
    const auto& live = flow_->liveNavigation();
    return live.active && live.sessionId == session_;
}

bool RemoteNavigationRun::start(contracts::LocationSource* input) {
    stop();
    error_.clear();
    if (!flow_ || !input) return false;
    const auto start = flow_->startPoint(), destination = flow_->state().destination;
    session_ = start && destination ? flow_->startExternalNavigation() : 0;
    if (!session_) {
        error_ = QStringLiteral("请先打开地图并计算路线");
        return false;
    }
    route_ = flow_->state().route;
    if (const auto& known = flow_->state().guidance) guidance_ = *known;
    request_ = {newRequestId("c_"), flow_->state().routeHandle, {}};
    // 没有编号说明显示的是重算后的路线：从它的起点出发，而不是最初的起点。
    const bool rerouted = request_.routeId.isEmpty();
    query_ = {datasetId_, rerouted ? route_.first() : *start, *destination, app::routeModeKey(flow_->state().routeMode)};
    if (rerouted) request_.route = query_;
    input_ = input;
    connect(input, &contracts::LocationSource::positionUpdated, this, &RemoteNavigationRun::onFix);
    state_ = {};
    state_.preparing = true;
    link_.clear();
    nextSequence_ = lastTimestampMs_ = spoken_ = 0;
    shared_.session.clear();
    shared_.samples.clear();
    shared_.pause.reset();
    shared_.refresh = false;
    shared_.routeRevision = 0;
    cancelled_ = std::make_shared<std::atomic_bool>(false);
    running_ = true;
    positions_ = std::thread([this] { positionLoop(); });
    return true;
}

void RemoteNavigationRun::stop() {
    const bool wasOurs = running_ && ours();
    running_ = false;
    closeSession();
    if (input_) disconnect(input_, nullptr, this, nullptr);
    input_ = nullptr;
    if (wasOurs) flow_->stopNavigation();
    state_ = {};
    guidance_ = {};
    link_.clear();
    snapshot_.reset();
    matched_.reset();
    distanceToRouteM_.reset();
    matchedSeq_ = 0;
    arrived_ = paused_ = arrivalHeld_ = false;
}

void RemoteNavigationRun::closeSession() {
    if (!cancelled_) return;
    *cancelled_ = true;
    { const std::lock_guard<std::mutex> lock(shared_.lock); }
    shared_.wake.notify_all();
    // 请求每 50 毫秒检查一次取消标志，这里不会等待网络。
    if (positions_.joinable()) positions_.join();
    if (events_.joinable()) events_.join();
    cancelled_.reset();
    if (shared_.session.isEmpty()) return;
    // 断网时稍后再试；仍送不到时，服务端闲置 5 分钟后自行结束。退出程序时不再等待。
    QThreadPool::globalInstance()->start([client = client_, path = QStringLiteral("/navigation/sessions/%1/actions").arg(shared_.session)] {
        ApiClient::Call call;
        call.path = path;
        call.jsonBody = protocol::navigationActionBody({newRequestId("a_"), QStringLiteral("stop"), {}});
        call.timeoutMs = 3000;
        for (int waitMs : {0, 2000, 5000, 10000, 20000}) {
            for (int waited = 0; waited < waitMs; waited += 50) {
                if (QCoreApplication::closingDown()) return;
                QThread::msleep(50);
            }
            try { client->request(call, nullptr); return; }
            catch (const RemoteError& e) { if (!e.code.isEmpty() && e.retryAfterMs <= 0) return; }  // 会话已经结束
            catch (const std::exception&) { return; }
        }
    });
    shared_.session.clear();
}

void RemoteNavigationRun::setPaused(bool paused) {
    NavigationRun::setPaused(paused);
    if (!running_ || arrived_) return;
    {
        const std::lock_guard<std::mutex> lock(shared_.lock);
        shared_.pause = paused;
    }
    shared_.wake.notify_all();
}

app::NavigationActivity RemoteNavigationRun::activity() const {
    app::NavigationActivity a;
    if (!running_ || arrived_) return a;
    a.preparing = state_.preparing;
    a.rerouting = state_.rerouting;
    a.wrongWay = state_.wrongWay;
    a.locationLost = state_.locationLost;
    a.offRoute = state_.offRouteNow;
    a.matchProblem = state_.message;
    a.linkProblem = link_;
    return a;
}

void RemoteNavigationRun::onFix(const contracts::PositionSample& fix) {
    if (!running_ || arrived_ || !input_ || fix.sessionId != input_->sessionId() || fix.coordinate.crs != contracts::CoordinateSystem::WGS84) return;
    if (fix.timestampMs <= lastTimestampMs_) return;  // 定位源重启或系统时间被改小，等它追上
    lastTimestampMs_ = fix.timestampMs;
    protocol::LocationSample s{++nextSequence_, fix.timestampMs, {fix.coordinate.longitudeDeg, fix.coordinate.latitudeDeg}, fix.horizontalAccuracyM, fix.speedMps, fix.bearingDeg};
    {
        const std::lock_guard<std::mutex> lock(shared_.lock);
        shared_.simulated = input_->kind() != contracts::SourceKind::Real;
        shared_.samples.push_back(s);
        while (shared_.samples.size() > std::size_t(protocol::kMaxLocationSamples) || shared_.samples.front().timestampMs < s.timestampMs - kFreshMs) shared_.samples.pop_front();
    }
    shared_.wake.notify_all();
}

void RemoteNavigationRun::deliver(std::function<void()> f) {
    // stop() 先等网络线程结束，再改变 cancelled_；之后才执行到的结果据此丢弃。
    QMetaObject::invokeMethod(this, [this, token = cancelled_, f = std::move(f)] { if (!*token && token == cancelled_ && running_) f(); }, Qt::QueuedConnection);
}

void RemoteNavigationRun::setLink(const QString& problem) {
    deliver([this, problem] {
        if (link_ == problem) return;
        link_ = problem;
        emit changed();
    });
}

bool RemoteNavigationRun::pauseFor(int ms) {
    std::unique_lock<std::mutex> lock(shared_.lock);
    shared_.wake.wait_for(lock, std::chrono::milliseconds(ms), [this] { return cancelled_->load(); });
    return !*cancelled_;
}

bool RemoteNavigationRun::recover(const RemoteError& error, int* failures) {
    if (*cancelled_) return false;
    using contracts::StorageErrorCode;
    const bool temporary = error.code.isEmpty() || error.kind == StorageErrorCode::Busy || error.kind == StorageErrorCode::Timeout || error.code == QLatin1String("INTERNAL");
    if (!temporary) {
        const QString reason = QStringLiteral("服务器上的导航已结束：%1").arg(QString::fromUtf8(error.what()));
        deliver([this, reason] { fail(reason); });
        return false;
    }
    setLink(error.code.isEmpty() ? QStringLiteral("连接中断，正在重连…") : QStringLiteral("%1，正在重试…").arg(QString::fromUtf8(error.what())));
    const int delay = std::min(5000, 1000 << std::min((*failures)++, 3));
    return pauseFor(std::max(delay, error.retryAfterMs));
}

bool RemoteNavigationRun::openSession() {
    for (int failures = 0;;) {
        ApiClient::Call call;
        call.path = QStringLiteral("/navigation/sessions");
        call.jsonBody = protocol::navigationStartBody(request_);
        call.timeoutMs = kCreateTimeoutMs;
        call.maxBytes = 32 * 1024 * 1024;
        try {
            NavigationState state;
            QString problem;
            if (!protocol::parseNavigationCreated(client_->request(call, cancelled_), &state, &problem)) unreadable(problem);
            {
                const std::lock_guard<std::mutex> lock(shared_.lock);
                shared_.session = state.sessionId;
                shared_.routeRevision = state.routeRevision;
            }
            setLink({});
            deliver([this, state] { apply(state); });
            return true;
        } catch (const RemoteError& e) {
            if (*cancelled_) return false;
            if (e.code == QLatin1String("ROUTE_EXPIRED") && !request_.route) {
                request_.routeId.clear();  // 规划后过了太久，让服务端按同样的起终点重新计算
                request_.route = query_;
                continue;
            }
            // 有错误码说明服务端明确拒绝（人数已满等），重试没有意义；网络问题再试几次。
            const bool refused = !e.code.isEmpty() && e.code != QLatin1String("TIMEOUT");
            if (refused || failures + 1 >= kCreateAttempts) {
                const QString reason = QStringLiteral("无法开始在线导航：") + QString::fromUtf8(e.what());
                deliver([this, reason] { fail(reason); });
                return false;
            }
            if (!recover(e, &failures)) return false;
        }
    }
}

NavigationState RemoteNavigationRun::fetchState(qint64 sequence, int waitMs) {
    ApiClient::Call call;
    {
        const std::lock_guard<std::mutex> lock(shared_.lock);
        call.path = QStringLiteral("/navigation/sessions/%1/snapshot").arg(shared_.session);
        call.query.addQueryItem(QStringLiteral("knownRouteRevision"), QString::number(shared_.routeRevision));
    }
    if (waitMs > 0) {
        call.query.addQueryItem(QStringLiteral("positionSequence"), QString::number(sequence));
        call.query.addQueryItem(QStringLiteral("waitMs"), QString::number(waitMs));
    }
    call.timeoutMs = kQuickTimeoutMs;
    call.maxBytes = 32 * 1024 * 1024;
    NavigationState state;
    QString problem;
    if (!protocol::parseNavigationState(client_->request(call, cancelled_), &state, &problem)) unreadable(problem);
    const std::lock_guard<std::mutex> lock(shared_.lock);
    if (state.route) shared_.routeRevision = std::max(shared_.routeRevision, state.routeRevision);
    return state;
}

void RemoteNavigationRun::positionLoop() {
    if (!openSession()) return;
    events_ = std::thread([this] { eventLoop(); });  // stop() 先等本线程，再等它
    const QString path = QStringLiteral("/navigation/sessions/%1/").arg(shared_.session);
    int failures = 0;
    while (!*cancelled_) {
        QVector<protocol::LocationSample> batch;
        std::optional<bool> pause;
        bool simulated = false;
        {
            std::unique_lock<std::mutex> lock(shared_.lock);
            shared_.wake.wait_for(lock, std::chrono::milliseconds(kIdleRefreshMs), [this] {
                return *cancelled_ || !shared_.samples.empty() || shared_.pause || shared_.refresh; });
            if (*cancelled_) return;
            batch = QVector<protocol::LocationSample>(shared_.samples.begin(), shared_.samples.end());
            pause = shared_.pause;
            simulated = shared_.simulated;
            shared_.refresh = false;
        }
        try {
            if (pause) {
                ApiClient::Call call;
                call.path = path + QStringLiteral("actions");
                call.jsonBody = protocol::navigationActionBody({newRequestId("a_"), *pause ? QStringLiteral("pause") : QStringLiteral("resume"), {}});
                client_->request(call, cancelled_);
                const std::lock_guard<std::mutex> lock(shared_.lock);
                if (shared_.pause == pause) shared_.pause.reset();
            }
            if (!batch.isEmpty()) {
                ApiClient::Call call;
                call.path = path + QStringLiteral("locations");
                call.jsonBody = protocol::locationUploadBody({simulated, batch});
                client_->request(call, cancelled_);
                const std::lock_guard<std::mutex> lock(shared_.lock);
                while (!shared_.samples.empty() && shared_.samples.front().sequence <= batch.last().sequence) shared_.samples.pop_front();
            }
            const auto state = fetchState(batch.isEmpty() ? 0 : batch.last().sequence, batch.isEmpty() ? 0 : kMatchWaitMs);
            failures = 0;
            setLink({});
            deliver([this, state] { apply(state); });
        } catch (const RemoteError& e) {
            if (!recover(e, &failures)) return;
        }
    }
}

void RemoteNavigationRun::eventLoop() {
    QString path;
    {
        const std::lock_guard<std::mutex> lock(shared_.lock);
        path = QStringLiteral("/navigation/sessions/%1/events").arg(shared_.session);
    }
    qint64 after = 0;
    for (int failures = 0; !*cancelled_;) {
        ApiClient::Call call;
        call.path = path;
        call.query.addQueryItem(QStringLiteral("after"), QString::number(after));
        call.query.addQueryItem(QStringLiteral("waitMs"), QString::number(kEventWaitMs));
        call.timeoutMs = kEventWaitMs + 10000;
        call.longPoll = true;
        try {
            protocol::NavigationNotices notices;
            QString problem;
            if (!protocol::parseNavigationNotices(client_->request(call, cancelled_), &notices, &problem)) unreadable(problem);
            failures = 0;
            bool refresh = notices.missed, arrived = false;
            QVector<protocol::NavigationNotice> events;
            for (const auto& e : std::as_const(notices.events)) {
                if (e.type == QLatin1String("announcement")) {
                    // 断线重连后，早已过时的提示不再补播。
                    if (notices.serverTimeMs - e.timestampMs > e.validForMs) continue;
                } else refresh = true;
                arrived = arrived || e.type == QLatin1String("arrived");
                events.append(e);
            }
            // 到达后的最终状态与事件一起交给界面：先播报，再显示到达。
            std::optional<NavigationState> last;
            if (arrived) last = fetchState(0, 0);
            deliver([this, events, last] {
                if (last) state_ = *last;
                apply(events);
            });
            // 取最终状态时断网会跳到下面重试，那时要能再收到这些事件；已播报的由 spoken_ 挡住。
            after = std::max(after, notices.lastSequence);
            if (arrived) return;
            if (refresh) {
                { const std::lock_guard<std::mutex> lock(shared_.lock); shared_.refresh = true; }
                shared_.wake.notify_all();
            }
        } catch (const RemoteError& e) {
            if (!recover(e, &failures)) return;
        }
    }
}

void RemoteNavigationRun::apply(NavigationState state) {
    if (arrived_) return;
    const bool newer = state.route && state.routeRevision >= state_.routeRevision;
    if (newer) guidance_ = guidanceOf(*state.route);
    if (newer && state.route->polyline != route_) {
        route_ = state.route->polyline;
        flow_->replaceExternalRoute(session_, route_, state.route->distanceMeters);
        if (!running_) return;
        emit routeReplaced();
        if (!running_) return;
    }
    // 另一个线程取回的较旧快照。
    const bool stale = state.position && state_.position && state.position->sequence < state_.position->sequence && state.routeRevision == state_.routeRevision;
    state.route.reset();
    if (stale) return;
    const bool moved = state.position && (!matched_ || state.position->sequence != qint64(matchedSeq_));
    state_ = std::move(state);
    if (state_.status == QLatin1String("arrived")) return emit changed();  // 由事件线程按顺序播报后再算到达
    if (state_.position) {
        const auto& p = *state_.position;
        matched_ = p.at;
        matchedSeq_ = std::uint64_t(p.sequence);
        distanceToRouteM_ = state_.distanceToRouteMeters;
        contracts::NavigationSnapshot s;
        s.status = contracts::NavigationStatus::Navigating;
        s.paused = paused_;
        s.source = input_ && input_->kind() == contracts::SourceKind::Real ? contracts::SourceKind::Real : contracts::SourceKind::Mock;
        s.dataVersion = QStringLiteral("p1-map-server");
        s.updatedAtMs = state_.serverTimeMs;
        contracts::PositionSample at;
        at.coordinate = {contracts::CoordinateSystem::WGS84, p.at.y(), p.at.x(), {}};
        at.speedMps = p.speedMps;
        at.bearingDeg = p.bearingDegrees;
        at.horizontalAccuracyM = p.accuracyMeters;
        at.seq = matchedSeq_;
        at.source = s.source;
        s.currentPosition = at;
        s.remainingDistanceM = state_.remainingDistanceMeters;
        s.remainingDurationSec = state_.estimatedRemainingSeconds;
        if (const auto& m = state_.nextManeuver) {
            s.guidance = contracts::GuidanceInstruction{protocol::maneuverKind(m->type), m->displayText.isEmpty() ? m->instruction : m->displayText, m->distanceMeters, std::uint32_t(m->index)};
            s.guidanceIndex = std::uint32_t(m->index);
        }
        snapshot_ = std::move(s);
        if (moved) emit positionMatched();
        if (!running_) return;
    }
    emit changed();
}

void RemoteNavigationRun::apply(const QVector<protocol::NavigationNotice>& events) {
    for (const auto& e : events) {
        if (e.sequence <= spoken_) continue;
        spoken_ = e.sequence;
        if (e.type == QLatin1String("announcement")) emit announcement(e.text, e.urgent);
        else if (e.type == QLatin1String("stopped")) return fail(QStringLiteral("服务器结束了这次导航"));
        else if (e.type == QLatin1String("arrived")) {
            // 最终状态已在 state_ 中：把位置停在终点附近，剩余距离为 0。
            NavigationState last = state_;
            last.status = QStringLiteral("navigating");
            state_.position.reset();
            apply(last);
            if (!running_) return;
            arrived_ = true;
            if (snapshot_) {
                snapshot_->status = contracts::NavigationStatus::Arrived;
                if (snapshot_->currentPosition) snapshot_->currentPosition->speedMps = 0.0;
            }
            closeSession();
            if (ours()) flow_->stopNavigation();
            emit reachedDestination();
            if (running_) emit changed();
            return;
        }
        if (!running_) return;
    }
}

void RemoteNavigationRun::fail(const QString& reason) {
    if (!running_) return;
    stop();
    emit failed(reason);
}

}  // namespace p1::remote
