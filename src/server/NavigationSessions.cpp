#include "server/NavigationSessions.h"

#include "app/NavigationRun.h"
#include "contracts/LocationSource.h"

#include <QDateTime>
#include <QEventLoop>
#include <QFutureWatcher>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <chrono>
#include <deque>
#include <future>

namespace p1::server {
using protocol::ErrorCode;
using protocol::NavigationNotice;
using protocol::NavigationState;
using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

namespace {
constexpr std::size_t kMaxNotices = 500, kMaxEndedSessions = 256;
constexpr std::chrono::seconds kKeepEvents(60), kKeepEnded(600);
constexpr int kMaxQueuedUploads = 50;

qint64 wallMs() { return QDateTime::currentMSecsSinceEpoch(); }
[[noreturn]] void stopWaiting() { throw std::runtime_error("cancelled"); }

// 客户端上传的定位点作为一种定位来源。
class UploadedLocations final : public contracts::LocationSource {
public:
    using LocationSource::LocationSource;
    void start() override {
        if (status_ == contracts::LocationStatus::Active) return;
        status_ = contracts::LocationStatus::Active;
        emit statusChanged(status_);
    }
    void stop() override { status_ = contracts::LocationStatus::Stopped; }
    contracts::LocationStatus status() const override { return status_; }
    contracts::SourceKind kind() const override { return kind_; }
    std::uint64_t sessionId() const override { return 1; }
    void publish(bool simulated, const protocol::LocationSample& s) {
        if (status_ != contracts::LocationStatus::Active) return;
        kind_ = simulated ? contracts::SourceKind::Mock : contracts::SourceKind::Real;
        contracts::PositionSample fix;
        fix.coordinate = {contracts::CoordinateSystem::WGS84, s.at.y(), s.at.x(), {}};
        fix.timestampMs = s.timestampMs;
        fix.seq = std::uint64_t(s.sequence);
        fix.sessionId = sessionId();
        fix.source = kind_;
        fix.horizontalAccuracyM = s.accuracyMeters;
        fix.speedMps = s.speedMps;
        fix.bearingDeg = s.bearingDegrees;
        emit positionUpdated(fix);
    }
private:
    contracts::LocationStatus status_ = contracts::LocationStatus::Idle;
    contracts::SourceKind kind_ = contracts::SourceKind::Real;
};

class SessionWorker;
}  // namespace

// 一个会话的公告板。除注明的以外都由 lock 保护。
struct NavigationSession {
    QString id, clientRequestId;  // 创建后不变
    std::mutex lock;
    std::condition_variable changed;
    bool ready = false, arrived = false, ended = false;
    QString failure;                  // 没能开始的原因
    NavigationState state;            // 不含路线、事件序号和时间
    std::shared_ptr<const protocol::RouteResult> route;
    std::deque<NavigationNotice> notices;
    qint64 lastNotice = 0, acceptedSequence = 0, lastTimestampMs = 0;
    int queuedUploads = 0;
    quint64 waiter = 0;               // 最新的事件等待者
    std::deque<std::pair<QString, protocol::NavigationActionResult>> actions;  // 最近执行过的动作
    Clock::time_point touched = Clock::now(), arrivedAt, endedAt;
    SessionWorker* worker = nullptr;  // 只在会话线程的事件循环运行期间非空
    std::unique_ptr<QThread> thread;  // 由 NavigationSessions::mutex_ 保护；结束并回收后为空

    // 以下须在持有 lock 时调用。
    void push(NavigationNotice notice) {
        if (ended) return;
        notice.sequence = ++lastNotice;
        notice.timestampMs = wallMs();
        notices.push_back(std::move(notice));
        if (notices.size() > kMaxNotices) notices.pop_front();
        changed.notify_all();
    }
    void push(const char* type) { NavigationNotice n; n.type = QLatin1String(type); push(std::move(n)); }
    void requireAlive() const {
        if (ended) throw ApiProblem(ErrorCode::SessionEnded, QStringLiteral("这次导航已经结束"));
    }
    NavigationState current(bool withRoute) const {
        NavigationState s = state;
        s.serverTimeMs = wallMs();
        s.lastEventSequence = lastNotice;
        if (withRoute && route) s.route = *route;
        return s;
    }
};

namespace {

// 会话线程上的部分；所有成员只在该线程访问。
class SessionWorker final : public QObject {
public:
    SessionWorker(NavigationSession& board, const PlannedRoute& planned, NavigationSessions::Planner planner, QEventLoop& loop)
        : board_(board), planner_(std::move(planner)), loop_(loop), datasetId_(planned.datasetId), revision_(planned.revision),
          versionCode_(planned.datasetVersionCode), run_(&flow_) {
        pool_.setMaxThreadCount(1);
        flow_.setRouteAlgorithm(app::RouteAlgorithm::AStar);  // 不做预处理：重算只用一两次，直接用 A*
        connect(&run_, &app::NavigationRun::announcement, this, [this](const QString& text, bool urgent) {
            NavigationNotice n;
            n.type = QStringLiteral("announcement");
            n.text = text;
            n.urgent = urgent;
            n.validForMs = run_.arrived() ? 60000 : urgent ? 5000 : 8000;
            push(std::move(n));
        });
        connect(&run_, &app::NavigationRun::changed, this, [this] { publish(); });
        // 一次匹配完全结束后才会执行：单独一个点还不能匹配，也算处理完，客户端不必一直等。
        settled_.setSingleShot(true);
        settled_.setInterval(0);
        connect(&settled_, &QTimer::timeout, this, [this] {
            if (flow_.navigationTaskCount() > 0 || processed_ == fed_) return;
            processed_ = fed_;
            publish();
        });
        connect(&flow_, &app::NavigationWorkflow::changed, &settled_, qOverload<>(&QTimer::start));
        connect(&run_, &app::NavigationRun::routeReplaced, this, [this] { routeChanged(describeRoute(datasetId_, versionCode_, flow_.state(), run_.guidance())); });
        connect(&run_, &app::NavigationRun::reachedDestination, this, [this] {
            cancelPlanning();
            const std::lock_guard<std::mutex> lock(board_.lock);
            board_.arrived = true;
            board_.arrivedAt = Clock::now();
            board_.push("arrived");
        });
        connect(&run_, &app::NavigationRun::interrupted, this, [this] { finish("error"); });
        connect(&run_, &app::NavigationRun::failed, this, [this] { finish("error"); });
        connect(&flow_, &app::NavigationWorkflow::navigationRerouteRequested, this, [this] {
            // run_ 先收到同一信号，“您已偏离路线”的播报排在这两条事件之前。
            if (!std::exchange(offRouteSent_, true)) push("offRoute");
            push("rerouting");
        });
        connect(&flow_, &app::NavigationWorkflow::navigationRerouteFinished, this, [this](const contracts::RoutePlanResult&, const QString& error) {
            if (!error.isEmpty()) rerouteFailed(error);
        });

        push("sessionStarted");
        {
            const std::lock_guard<std::mutex> lock(board_.lock);
            board_.route = std::make_shared<const protocol::RouteResult>(planned.description);
        }
        flow_.openRoute(planned.result);
        source_.start();
        started_ = run_.begin(&source_, false);
        if (started_) publish();
        else {
            const std::lock_guard<std::mutex> lock(board_.lock);
            board_.failure = run_.error();
            board_.ended = true;
        }
    }
    ~SessionWorker() override {
        cancelPlanning();
        run_.stop();
        pool_.waitForDone();
    }
    bool started() const { return started_; }

    void feed(bool simulated, const QVector<protocol::LocationSample>& samples) {
        {
            const std::lock_guard<std::mutex> lock(board_.lock);
            --board_.queuedUploads;
        }
        simulated_ = simulated;
        for (const auto& s : samples) {
            if (paused_ || run_.arrived()) return;
            lastFix_ = s.at;
            fed_ = s.sequence;
            source_.publish(simulated, s);
        }
    }

    void setPaused(bool paused) {
        if (paused_ == paused || run_.arrived()) return;
        paused_ = paused;
        run_.setPaused(paused);
        push(paused ? "paused" : "resumed");
        if (paused) flow_.pauseNavigation();
        else flow_.resumeNavigation();
        publish();
    }

    void reroute(const std::optional<QPointF>& destination) {
        const auto& state = flow_.state();
        const QPointF from = run_.matched() ? *run_.matched() : lastFix_.value_or(state.route.first());
        const protocol::RouteQuery query{datasetId_, from, destination.value_or(state.destination.value_or(state.route.last())), state.routeMode == app::RouteMode::Driving};
        cancelPlanning();
        planning_ = std::make_shared<std::atomic_bool>(false);
        push("rerouting");
        publish();
        struct Outcome { std::shared_ptr<const PlannedRoute> route; QString problem; };
        auto* watcher = new QFutureWatcher<Outcome>(this);
        connect(watcher, &QFutureWatcher<Outcome>::finished, this, [this, watcher, token = planning_] {
            const auto outcome = watcher->result();
            watcher->deleteLater();
            if (*token) return;  // 已被更新的请求、到达或结束取代
            planning_.reset();
            if (!outcome.route) rerouteFailed(outcome.problem);
            else if (outcome.route->revision != revision_) rerouteFailed(QStringLiteral("服务器上的地图已更新，请结束这次导航后重新规划"));
            else install(*outcome.route);
        });
        watcher->setFuture(QtConcurrent::run(&pool_, [planner = planner_, query, token = planning_]() -> Outcome {
            try { return {planner(query, token), {}}; }
            catch (const ApiProblem& e) { return {nullptr, e.message()}; }
            catch (const std::exception&) { return {nullptr, QStringLiteral("服务器暂时无法计算路线")}; }
        }));
    }

    void finish(const char* reason) {
        cancelPlanning();
        run_.stop();
        lastFix_.reset();
        {
            const std::lock_guard<std::mutex> lock(board_.lock);
            if (board_.ended) return;
            NavigationNotice n;
            n.type = QStringLiteral("stopped");
            n.reason = QLatin1String(reason);
            board_.push(std::move(n));
            board_.ended = true;
            board_.endedAt = Clock::now();
            board_.route.reset();
            board_.state = {};
            board_.changed.notify_all();
        }
        loop_.quit();
    }

private:
    void push(const char* type) { const std::lock_guard<std::mutex> lock(board_.lock); board_.push(type); }
    void push(NavigationNotice notice) { const std::lock_guard<std::mutex> lock(board_.lock); board_.push(std::move(notice)); }
    void cancelPlanning() { if (planning_) *planning_ = true; planning_.reset(); }

    void rerouteFailed(const QString& why) {
        NavigationNotice n;
        n.type = QStringLiteral("rerouteFailed");
        n.message = why;
        push(std::move(n));
        publish();
    }

    void routeChanged(protocol::RouteResult route) {
        ++routeRevision_;
        offRouteSent_ = false;
        const std::lock_guard<std::mutex> lock(board_.lock);
        board_.route = std::make_shared<const protocol::RouteResult>(std::move(route));
        board_.state.routeRevision = routeRevision_;
        NavigationNotice n;
        n.type = QStringLiteral("routeUpdated");
        n.routeRevision = routeRevision_;
        board_.push(std::move(n));
    }

    // 主动重算（可能换了目的地）：换上新路线和新路网，会话和事件序号不变。
    void install(const PlannedRoute& planned) {
        run_.stop();
        flow_.openRoute(planned.result);
        routeChanged(planned.description);
        if (!run_.begin(&source_, true)) return finish("error");
        if (paused_) { run_.setPaused(true); flow_.pauseNavigation(); }
        publish();
    }

    void publish() {
        const auto activity = run_.activity();
        if (!run_.deviating()) offRouteSent_ = false;
        NavigationState s;
        s.sessionId = board_.id;
        s.status = run_.arrived() ? QStringLiteral("arrived") : run_.deviating() || activity.rerouting ? QStringLiteral("offRoute") : QStringLiteral("navigating");
        s.message = activity.matchProblem;
        s.routeRevision = routeRevision_;
        s.processedSequence = processed_;
        s.paused = paused_;
        s.preparing = activity.preparing;
        s.locationLost = activity.locationLost;
        s.rerouting = activity.rerouting || planning_;
        s.wrongWay = activity.wrongWay;
        s.offRouteNow = activity.offRoute;
        s.simulated = simulated_;
        s.distanceToRouteMeters = run_.distanceToRouteM();
        if (const auto& shown = run_.snapshot()) {
            if (shown->currentPosition) {
                const auto& p = *shown->currentPosition;
                s.position = protocol::NavigationPosition{{p.coordinate.longitudeDeg, p.coordinate.latitudeDeg}, p.bearingDeg, p.speedMps, p.horizontalAccuracyM, qint64(run_.matchedSeq())};
            }
            s.remainingDistanceMeters = shown->remainingDistanceM;
            s.estimatedRemainingSeconds = shown->remainingDurationSec;
            if (const auto& g = shown->guidance) {
                const auto& maneuvers = run_.guidance().maneuvers;
                const QString road = int(g->index) < maneuvers.size() ? maneuvers[int(g->index)].roadName : QString();
                const QString action = app::guidance::maneuverAction(g->kind);
                s.nextManeuver = protocol::NextManeuver{int(g->index), protocol::maneuverType(g->kind),
                    action.isEmpty() ? QStringLiteral("直行到达目的地") : road.isEmpty() ? action : action + QStringLiteral("，进入") + road, road, g->text, g->distanceToManeuverM};
            }
        }
        const std::lock_guard<std::mutex> lock(board_.lock);
        if (board_.ended) return;
        if (s.locationLost != board_.state.locationLost && !paused_) board_.push(s.locationLost ? "locationLost" : "locationRecovered");
        board_.state = std::move(s);
        board_.changed.notify_all();
    }

    NavigationSession& board_;
    const NavigationSessions::Planner planner_;
    QEventLoop& loop_;
    const QString datasetId_, revision_;
    const int versionCode_;
    QThreadPool pool_;
    app::NavigationWorkflow flow_;
    UploadedLocations source_;
    app::LocalNavigationRun run_;
    std::shared_ptr<std::atomic_bool> planning_;  // 主动重算的取消标志；非空表示正在计算
    std::optional<QPointF> lastFix_;
    QTimer settled_;
    qint64 fed_ = 0, processed_ = 0;
    int routeRevision_ = 1;
    bool started_ = false, paused_ = false, simulated_ = false, offRouteSent_ = false;
};

// 在会话线程执行；会话已经结束时返回 false。须持有 session.lock。
template <typename F> bool post(NavigationSession& session, F f) {
    if (session.ended || !session.worker) return false;
    return QMetaObject::invokeMethod(session.worker, [worker = session.worker, f = std::move(f)] { f(*worker); }, Qt::QueuedConnection);
}

void waitFor(NavigationSession& session, std::unique_lock<std::mutex>& lock, int waitMs, const NavigationSessions::Cancel& cancelled, const std::function<bool()>& done) {
    const auto deadline = Clock::now() + milliseconds(waitMs);
    while (!done() && !session.ended && Clock::now() < deadline) {
        if (*cancelled) stopWaiting();
        session.changed.wait_until(lock, std::min(deadline, Clock::now() + milliseconds(100)));
    }
}

}  // namespace

NavigationSessions::NavigationSessions(SessionLimits limits, Planner planner)
    : limits_(limits), planner_(std::move(planner)), cleaner_([this] { clean(); }) {}

NavigationSessions::~NavigationSessions() { stop(); }

std::shared_ptr<NavigationSession> NavigationSessions::find(const QString& id) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const auto it = entries_.find(id);
    if (it == entries_.end()) throw ApiProblem(ErrorCode::SessionNotFound, QStringLiteral("没有这次导航，请重新开始"));
    return it->second;
}

int NavigationSessions::active() {
    const std::lock_guard<std::mutex> lock(mutex_);
    return starting_ + int(std::count_if(entries_.begin(), entries_.end(), [](const auto& e) { return bool(e.second->thread); }));
}

NavigationState NavigationSessions::create(const QString& clientRequestId, const std::function<std::shared_ptr<const PlannedRoute>()>& route,
                                           bool withRoute, const Cancel& cancelled) {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto pause = [&] { if (*cancelled) stopWaiting(); changed_.wait_for(lock, milliseconds(100)); };
    // 客户端没有收到上次的响应而重试：返回已有的会话；还在创建则等它完成。
    while (!clientRequestId.isEmpty()) {
        for (const auto& [id, entry] : entries_) {
            if (entry->clientRequestId != clientRequestId) continue;
            const std::lock_guard<std::mutex> board(entry->lock);
            if (entry->ended) continue;
            entry->touched = Clock::now();
            return entry->current(withRoute);
        }
        if (!creating_.count(clientRequestId)) break;
        pause();
    }
    // 刚结束的会话还占着内存，稍等它们释放。
    for (const auto deadline = Clock::now() + std::chrono::seconds(3);;) {
        if (stopping_) throw ApiProblem(ErrorCode::ServerBusy, QStringLiteral("服务器正在停止"));
        int busy = starting_, ending = 0;
        for (const auto& [id, entry] : entries_) {
            if (!entry->thread) continue;
            ++busy;
            const std::lock_guard<std::mutex> board(entry->lock);
            ending += entry->ended;
        }
        if (busy < limits_.maxSessions) break;
        if (ending == 0 || Clock::now() > deadline)
            throw ApiProblem(ErrorCode::SessionLimit, QStringLiteral("服务器同时导航的人数已满（最多 %1 个），请稍后再试").arg(limits_.maxSessions));
        pause();
    }
    ++starting_;
    if (!clientRequestId.isEmpty()) creating_.insert(clientRequestId);
    lock.unlock();
    // 无论成功还是失败，都归还名额并唤醒等待同一请求的线程。
    const std::shared_ptr<void> reserved(nullptr, [&](void*) {
        const std::lock_guard<std::mutex> guard(mutex_);
        --starting_;
        creating_.erase(clientRequestId);
        changed_.notify_all();
    });

    const auto planned = route();
    auto entry = std::make_shared<NavigationSession>();
    entry->id = newOpaqueId("n_");
    entry->clientRequestId = clientRequestId;
    entry->thread.reset(QThread::create([entry, planned, planner = planner_] {
        QEventLoop loop;
        SessionWorker worker(*entry, *planned, planner, loop);
        {
            const std::lock_guard<std::mutex> board(entry->lock);
            entry->ready = true;
            if (worker.started()) entry->worker = &worker;
        }
        entry->changed.notify_all();
        if (!worker.started()) return;
        loop.exec();
        const std::lock_guard<std::mutex> board(entry->lock);
        entry->worker = nullptr;
    }));
    entry->thread->setObjectName(QStringLiteral("p1-session"));
    entry->thread->start();
    std::unique_lock<std::mutex> board(entry->lock);
    entry->changed.wait(board, [&] { return entry->ready; });
    if (!entry->failure.isEmpty()) {
        board.unlock();
        entry->thread->wait();
        entry->thread.reset();
        throw ApiProblem(ErrorCode::Internal, entry->failure);
    }
    entry->touched = Clock::now();
    const auto state = entry->current(withRoute);
    board.unlock();
    lock.lock();
    entries_[entry->id] = entry;
    lock.unlock();
    return state;
}

protocol::LocationReceipt NavigationSessions::upload(const QString& id, const protocol::LocationUpload& locations) {
    const auto session = find(id);
    const std::lock_guard<std::mutex> lock(session->lock);
    session->requireAlive();
    session->touched = Clock::now();
    if (session->queuedUploads >= kMaxQueuedUploads) throw ApiProblem(ErrorCode::ServerBusy, QStringLiteral("服务器来不及处理定位，请稍后再试"));
    QVector<protocol::LocationSample> fresh;
    for (const auto& s : locations.samples) {
        if (s.sequence <= session->acceptedSequence || s.timestampMs <= session->lastTimestampMs) continue;
        session->acceptedSequence = s.sequence;
        session->lastTimestampMs = s.timestampMs;
        fresh.append(s);
    }
    if (!fresh.isEmpty() && post(*session, [simulated = locations.simulated, fresh](SessionWorker& w) { w.feed(simulated, fresh); })) ++session->queuedUploads;
    return {session->acceptedSequence, session->lastNotice};
}

NavigationState NavigationSessions::snapshot(const QString& id, int knownRevision, qint64 positionSequence, int waitMs, const Cancel& cancelled) {
    const auto session = find(id);
    std::unique_lock<std::mutex> lock(session->lock);
    session->touched = Clock::now();
    waitFor(*session, lock, waitMs, cancelled, [&] {
        const auto& s = session->state;
        return session->arrived || s.paused || s.processedSequence >= positionSequence || (s.position && s.position->sequence >= positionSequence);
    });
    session->requireAlive();
    session->touched = Clock::now();
    return session->current(knownRevision > 0 && knownRevision != session->state.routeRevision);
}

protocol::NavigationNotices NavigationSessions::events(const QString& id, qint64 after, int waitMs, const Cancel& cancelled) {
    const auto session = find(id);
    std::unique_lock<std::mutex> lock(session->lock);
    session->touched = Clock::now();
    const auto ticket = ++session->waiter;
    session->changed.notify_all();  // 之前的等待者立即返回
    waitFor(*session, lock, waitMs, cancelled, [&] { return session->lastNotice > after || session->waiter != ticket; });
    session->touched = Clock::now();
    protocol::NavigationNotices result;
    result.serverTimeMs = wallMs();
    result.lastSequence = session->lastNotice;
    result.missed = !session->notices.empty() && after + 1 < session->notices.front().sequence;
    for (const auto& n : session->notices) if (n.sequence > after) result.events.append(n);
    if (result.events.isEmpty()) session->requireAlive();  // “stopped” 已经取走，或太久以前就结束了
    return result;
}

protocol::NavigationActionResult NavigationSessions::act(const QString& id, const protocol::NavigationAction& action, const Cancel& cancelled) {
    const auto session = find(id);
    const bool stopping = action.action == QLatin1String("stop");
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    {
        const std::lock_guard<std::mutex> lock(session->lock);
        session->touched = Clock::now();
        for (const auto& [key, result] : session->actions) if (!action.clientActionId.isEmpty() && key == action.clientActionId) return result;
        if (stopping && session->ended) return {QStringLiteral("stopped"), false, session->lastNotice};
        session->requireAlive();
        if (!stopping && session->arrived) throw ApiProblem(ErrorCode::ActionNotAllowed, QStringLiteral("已经到达目的地，请重新规划路线"));
        const bool posted = post(*session, [action, stopping, done](SessionWorker& w) {
            if (stopping) w.finish("client");
            else if (action.action == QLatin1String("reroute")) w.reroute(action.destination);
            else w.setPaused(action.action == QLatin1String("pause"));
            done->set_value();
        });
        if (!posted) throw ApiProblem(ErrorCode::SessionEnded, QStringLiteral("这次导航已经结束"));
    }
    done.reset();
    while (finished.wait_for(milliseconds(50)) != std::future_status::ready) if (*cancelled) stopWaiting();
    try { finished.get(); } catch (const std::future_error&) {}  // 会话恰好先结束，下面按结束后的状态返回
    const std::lock_guard<std::mutex> lock(session->lock);
    if (!stopping) session->requireAlive();
    const protocol::NavigationActionResult result{session->ended ? QStringLiteral("stopped") : session->state.status, session->state.paused, session->lastNotice};
    if (!action.clientActionId.isEmpty()) {
        session->actions.emplace_back(action.clientActionId, result);
        if (session->actions.size() > 32) session->actions.pop_front();
    }
    changed_.notify_all();
    return result;
}

void NavigationSessions::clean() {
    const milliseconds interval(std::clamp(std::min(limits_.idleMs, limits_.arrivedMs) / 4, 20, 1000));
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        changed_.wait_for(lock, interval);
        routes_.prune();
        const auto now = Clock::now();
        std::vector<std::shared_ptr<NavigationSession>> finished;
        std::vector<std::pair<Clock::time_point, QString>> old;
        for (const auto& [id, entry] : entries_) {
            const std::lock_guard<std::mutex> board(entry->lock);
            if (entry->ended) {
                if (entry->thread) finished.push_back(entry);
                if (now - entry->endedAt > kKeepEvents) entry->notices.clear();
                old.emplace_back(entry->endedAt, id);
            } else if (entry->arrived && now - entry->arrivedAt > milliseconds(limits_.arrivedMs)) {
                post(*entry, [](SessionWorker& w) { w.finish("arrived"); });
            } else if (now - entry->touched > milliseconds(entry->state.paused ? limits_.pausedIdleMs : limits_.idleMs)) {
                post(*entry, [](SessionWorker& w) { w.finish("idle"); });
            }
        }
        std::sort(old.begin(), old.end());
        for (std::size_t i = 0; i < old.size(); ++i)
            if ((now - old[i].first > kKeepEnded || old.size() - i > kMaxEndedSessions) && !entries_[old[i].second]->thread) entries_.erase(old[i].second);
        if (finished.empty()) continue;
        // 线程退出前要等正在进行的计算停下，不能占着锁等。
        lock.unlock();
        for (const auto& entry : finished) entry->thread->wait();
        lock.lock();
        for (const auto& entry : finished) entry->thread.reset();
        changed_.notify_all();
    }
}

void NavigationSessions::stop() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    changed_.notify_all();
    if (cleaner_.joinable()) cleaner_.join();
    const std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& [id, entry] : entries_) {
        const std::lock_guard<std::mutex> board(entry->lock);
        post(*entry, [](SessionWorker& w) { w.finish("serverShutdown"); });
    }
    for (const auto& [id, entry] : entries_) {
        if (!entry->thread) continue;
        entry->thread->wait();
        entry->thread.reset();
    }
    entries_.clear();
}

}  // namespace p1::server
