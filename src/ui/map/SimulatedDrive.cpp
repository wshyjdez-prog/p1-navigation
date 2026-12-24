#include "ui/map/SimulatedDrive.h"

#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "navigation/SimulatedGpsLocationSource.h"

#include <QDateTime>

#include <algorithm>
#include <cmath>
#include <utility>

namespace p1::ui {

SimulatedDrive::SimulatedDrive(app::NavigationWorkflow* flow, QObject* parent)
    : QObject(parent), flow_(flow) {
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, [this] {
        const int elapsed = clock_.isValid() ? int(clock_.restart()) : kTickMs;
        tick(qBound(0, elapsed, 1000));
    });
}

SimulatedDrive::~SimulatedDrive() {
    timer_.stop();
    active_ = false;
    dropRun();
}

const std::optional<contracts::NavigationSnapshot>& SimulatedDrive::snapshot() const {
    static const std::optional<contracts::NavigationSnapshot> none;
    return run_ ? run_->snapshot() : none;
}

const app::guidance::RouteGuidance& SimulatedDrive::guidance() const {
    static const app::guidance::RouteGuidance none;
    return run_ ? run_->guidance() : none;
}

void SimulatedDrive::dropRun() {
    if (!run_) return;
    auto* run = std::exchange(run_, nullptr);
    disconnect(run, nullptr, this, nullptr);
    run->stop();
    run->deleteLater();  // this may be called from one of its signals
}

bool SimulatedDrive::start() { return begin(nullptr); }

bool SimulatedDrive::startReal(contracts::LocationSource* source) {
    if (!source) {
        stop();
        error_ = QStringLiteral("没有可用的真实定位源（GeoClue2 未编译进本程序）");
        return false;
    }
    return begin(source);
}

bool SimulatedDrive::begin(contracts::LocationSource* external) {
    stop();
    error_.clear();
    if (!flow_) return false;
    if (flow_->busy() || !flow_->map() || flow_->state().route.size() < 2) {
        error_ = QStringLiteral("请先加载地图并计算路线");
        return false;
    }
    if (!truth_.setRoute(flow_->state().route)) {
        error_ = QStringLiteral("路线无效，无法模拟导航");
        return false;
    }
    contracts::LocationSource* input = external;
    if (!external) {
        truth_.setSpeedMultiplier(multiplier_);
        truth_.start();
        // A new deterministic seed per run of this object: same order of runs -> same fixes.
        source_ = new navigation::SimulatedGpsLocationSource(
            this, navigation::GpsDriftModel::kDefaultSeed + ++runs_);
        input = source_;
    }
    using app::NavigationRun;
    auto* run = run_ = flow_->map()->createNavigation(flow_).release();
    run->setParent(this);
    connect(run, &NavigationRun::positionMatched, this, &SimulatedDrive::onMatched);
    connect(run, &NavigationRun::changed, this, &SimulatedDrive::changed);
    connect(run, &NavigationRun::routeReplaced, this, &SimulatedDrive::adoptRoute);
    connect(run, &NavigationRun::reachedDestination, this, &SimulatedDrive::onArrived);
    connect(run, &NavigationRun::announcement, this, [this](const QString& text, bool urgent) {
        spoken_.append(text);
        if (voiceEnabled_) emit announcement(text, urgent);
    });
    connect(run, &NavigationRun::interrupted, this, [this](const QString& reason) {
        error_ = reason;
        stop();
    });
    connect(run, &NavigationRun::failed, this, [this](const QString& reason) {
        stop();
        error_ = reason;
        emit failed(reason);
    });
    spoken_.clear();
    settledOnRoute_ = 0;
    arrived_ = paused_ = dragging_ = false;
    reroutes_ = 0;
    published_ = 0;
    run->holdArrival(!external);
    if (!run->start(input) || run != run_) {
        if (run == run_) error_ = run->error();
        dropRun();
        delete source_;
        source_ = nullptr;
        truth_.stop();
        return false;
    }
    active_ = true;
    if (external) {
        external_ = external;
        sourceStatus_ = external->status();
        externalConnections_.append(connect(external, &contracts::LocationSource::positionUpdated,
                                            this, &SimulatedDrive::onExternalFix));
        externalConnections_.append(connect(external, &contracts::LocationSource::statusChanged, this,
            [this](contracts::LocationStatus status) {
                sourceStatus_ = status;
                if (status == contracts::LocationStatus::Active) sourceError_.clear();
                emit changed();
            }));
        externalConnections_.append(connect(external, &contracts::LocationSource::errorOccurred, this,
            [this](const contracts::LocationError& error) {
                sourceError_ = error.message;
                emit changed();
            }));
        emit changed();
        external->start();  // status/fixes arrive asynchronously (D-Bus)
        return active_;
    }
    source_->start();
    epochMs_ = QDateTime::currentMSecsSinceEpoch();
    simTimeMs_ = 0;
    simClockMs_ = 0.0;
    publishFix();  // first fix right away
    clock_.restart();
    if (autoTick_) timer_.start();
    emit changed();
    return true;
}

void SimulatedDrive::stop() {
    const bool wasShown = active_ || source_ || external_;
    timer_.stop();
    clock_.invalidate();
    active_ = false;
    const bool unreachable = run_ && !run_->arrived() && !run_->activity().linkProblem.isEmpty();
    dropRun();
    if (source_) {
        source_->stop();
        source_->deleteLater();
        source_ = nullptr;
    }
    for (const auto& c : externalConnections_) disconnect(c);
    externalConnections_.clear();
    if (external_) external_->stop();
    external_ = nullptr;
    sourceStatus_.reset();
    sourceError_.clear();
    fixToRouteM_.reset();
    fixes_.clear();
    free_.reset();
    arrived_ = paused_ = dragging_ = false;
    truth_.stop();
    if (wasShown) emit changed();
    if (unreachable) emit notice(QStringLiteral("导航已停止。暂时联系不上服务器，恢复后会通知它；最迟 5 分钟后它也会自行结束"));
}

void SimulatedDrive::setPaused(bool paused) {
    if (!active_ || arrived_ || external_ || paused_ == paused) return;
    paused_ = paused;
    if (paused) truth_.pause();
    else truth_.resume();
    run_->setPaused(paused_);
    emit changed();
}

void SimulatedDrive::setSpeedMultiplier(double multiplier) {
    if (!std::isfinite(multiplier) || multiplier < 0.25 || multiplier > 16.0) return;
    multiplier_ = multiplier;
    truth_.setSpeedMultiplier(multiplier);
    emit changed();
}

void SimulatedDrive::setAutoTick(bool enabled) {
    autoTick_ = enabled;
    if (!enabled) timer_.stop();
    else if (active_ && !arrived_) {
        clock_.restart();
        timer_.start();
    }
}

void SimulatedDrive::tick(int wallElapsedMs) {
    if (!active_ || arrived_ || wallElapsedMs <= 0) return;
    bool moved = false;
    if (!dragging_ && !free_ && !paused_) {
        const double before = truth_.travelledM();
        truth_.advance(wallElapsedMs);
        moved = truth_.travelledM() != before;
    }
    simClockMs_ += wallElapsedMs * multiplier_;
    // One fix per real second while playing faster (fix spacing = multiplier seconds,
    // at most 4 s so the workflow's 5 s gap rule keeps the matching window): fmm runs
    // once per fix, and a result that arrives after a newer fix is discarded.
    const double interval = kGpsIntervalMs * std::clamp(multiplier_, 1.0, 4.0);
    bool published = false;
    for (int guard = 0; simClockMs_ >= interval && guard < 32 && active_ && !arrived_; ++guard) {
        simClockMs_ -= interval;
        simTimeMs_ += qint64(std::lround(interval));
        published = publishFix() || published;
    }
    if (simClockMs_ >= interval) simClockMs_ = 0.0;  // drop a backlog instead of a burst
    if (moved || published) emit changed();
}

std::optional<QPointF> SimulatedDrive::truePosition() const {
    if (!active_ || external_) return std::nullopt;  // real mode has no simulated truth
    if (free_) return free_;
    const auto& snapshot = truth_.snapshot();
    if (!snapshot || !snapshot->currentPosition) return std::nullopt;
    const auto& c = snapshot->currentPosition->coordinate;
    return QPointF(c.longitudeDeg, c.latitudeDeg);
}

bool SimulatedDrive::publishFix() {
    if (!source_) return false;
    const auto truth = truePosition();
    if (!truth) return false;
    std::optional<double> speed, bearing;
    if (!free_ && !dragging_) {
        const auto& position = truth_.snapshot()->currentPosition;
        speed = position->speedMps;
        bearing = position->bearingDeg;
    }
    // positionUpdated is delivered synchronously: the workflow may match,
    // stop or publish a new route inside this call.
    const auto fix = source_ ? source_->publish(truth->y(), truth->x(), epochMs_ + simTimeMs_, speed, bearing)
                             : std::nullopt;
    if (!fix || !active_) return false;  // the workflow may have stopped us inside publish()
    ++published_;
    fixes_.append(*fix);
    if (fixes_.size() > kFixHistory) fixes_.remove(0, fixes_.size() - kFixHistory);
    return true;
}

void SimulatedDrive::onExternalFix(const contracts::PositionSample& sample) {
    if (!active_ || arrived_ || !external_ || sample.sessionId != external_->sessionId() ||
        sample.coordinate.crs != contracts::CoordinateSystem::WGS84) return;
    navigation::GpsFix fix;
    fix.latitudeDeg = sample.coordinate.latitudeDeg;
    fix.longitudeDeg = sample.coordinate.longitudeDeg;
    fix.horizontalAccuracyM = sample.horizontalAccuracyM.value_or(0.0);
    fix.seq = sample.seq;
    ++published_;
    fixes_.append(fix);
    if (fixes_.size() > kFixHistory) fixes_.remove(0, fixes_.size() - kFixHistory);
    const auto hit = truth_.nearestOnRoute({fix.longitudeDeg, fix.latitudeDeg});
    fixToRouteM_ = hit ? std::optional<double>(hit->distanceM) : std::nullopt;
    emit changed();
}

void SimulatedDrive::onMatched() {
    if (!run_ || external_) return;
    // Released off the route but the matching keeps the vehicle on it (no deviation will be
    // declared): rejoin the route instead of waiting for a reroute that never comes.
    if (free_ && !dragging_) {
        const auto activity = run_->activity();
        const bool onRoute = run_->distanceToRouteM() && !activity.offRoute && !activity.rerouting;
        settledOnRoute_ = onRoute ? settledOnRoute_ + 1 : 0;
        if (settledOnRoute_ >= kSettleOnRouteFixes) {
            if (const auto hit = truth_.nearestOnRoute(*free_)) {
                truth_.seekTo(hit->travelledM);
                if (paused_ && !truth_.arrived()) truth_.pause();
                free_.reset();
                clock_.restart();
            }
            settledOnRoute_ = 0;
        }
    }
    // Real mode: the matched position alone (no simulated truth to reach the end).
    run_->holdArrival(free_ || !truth_.arrived());
}

void SimulatedDrive::onArrived() {
    arrived_ = true;
    timer_.stop();
    if (source_) source_->stop();
    if (external_) external_->stop();
}

void SimulatedDrive::adoptRoute() {
    const auto truth = truePosition();
    ++reroutes_;
    if (!truth_.setRoute(run_->route())) {
        error_ = QStringLiteral("重算路线无效");
        stop();
        return;
    }
    if (external_) return;
    truth_.setSpeedMultiplier(multiplier_);
    truth_.start();
    if (paused_) truth_.pause();
    if (dragging_) reroutedDuringDrag_ = true;
    else if (truth) {
        if (const auto hit = truth_.nearestOnRoute(*truth)) truth_.seekTo(hit->travelledM);
        free_.reset();
    }
}

void SimulatedDrive::beginDrag() {
    if (!active_ || arrived_ || external_) return;
    settledOnRoute_ = 0;
    free_ = truePosition();
    dragging_ = bool(free_);
    reroutedDuringDrag_ = false;
    emit changed();
}

void SimulatedDrive::dragTo(QPointF geo) {
    if (!dragging_ || !std::isfinite(geo.x()) || !std::isfinite(geo.y()) ||
        std::abs(geo.x()) > 180.0 || std::abs(geo.y()) > 85.0) return;
    free_ = geo;
    emit changed();
}

void SimulatedDrive::endDrag() {
    if (!dragging_) return;
    dragging_ = false;
    if (free_) {
        // The navigation re-planned from this spot: drive on along the new route.
        const auto hit = truth_.nearestOnRoute(*free_);
        if (hit && (reroutedDuringDrag_ || hit->distanceM <= kRejoinRouteM)) {
            truth_.seekTo(hit->travelledM);
            if (paused_ && !truth_.arrived()) truth_.pause();
            free_.reset();
        }
    }
    clock_.restart();
    emit changed();
}

QString SimulatedDrive::phase() const {
    if (!active_) return QStringLiteral("路线已就绪 · 模拟 GPS + 地图匹配");
    if (arrived_) return QStringLiteral("已到达目的地");
    if (!run_) return {};
    const auto live = run_->activity();
    if (!live.linkProblem.isEmpty()) return live.linkProblem;
    if (external_) {
        using contracts::LocationStatus;
        const auto status = sourceStatus_.value_or(LocationStatus::Idle);
        if (status == LocationStatus::PermissionDenied)
            return QStringLiteral("定位权限被拒绝：请在系统设置 → 隐私 → 定位服务中开启");
        if (status == LocationStatus::Unavailable)
            return QStringLiteral("定位服务不可用（GeoClue2）");
        if (status == LocationStatus::Idle || status == LocationStatus::Starting)
            return QStringLiteral("正在启动真实定位（GeoClue2）…");
        if (fixes_.isEmpty()) return QStringLiteral("等待首个真实定位（GeoClue2）");
        if (status == LocationStatus::NoFix) return QStringLiteral("暂时没有定位信号，保留当前路线");
        if (fixToRouteM_ && *fixToRouteM_ > kFarFromRouteM)
            return QStringLiteral("当前位置距路线 %1 km，不在路线附近").arg(*fixToRouteM_ / 1000.0, 0, 'f', 1);
    }
    if (dragging_) return QStringLiteral("拖动真实位置 · GPS 点随之生成");
    if (live.preparing) return QStringLiteral("准备匹配路网…");
    if (live.rerouting) return QStringLiteral("偏航确认，正在重新规划");
    if (live.wrongWay) return QStringLiteral("行驶方向与路线相反");
    if (const auto distance = run_->distanceToRouteM(); distance && *distance > 15.0)
        return QStringLiteral("匹配位置偏离路线 %1 m").arg(*distance, 0, 'f', 0);
    if (!live.matchProblem.isEmpty() && (!snapshot() || free_))
        return QStringLiteral("地图匹配未成功：") + live.matchProblem;
    if (free_) return QStringLiteral("已离开路线，等待偏航重算");
    if (!snapshot()) return QStringLiteral("等待首次地图匹配");
    if (external_) {
        const auto accuracy = fixes_.isEmpty() ? 0.0 : fixes_.back().horizontalAccuracyM;
        return accuracy > 0 ? QStringLiteral("导航中 · 真实定位 · 精度约 %1 m").arg(accuracy, 0, 'f', 0)
                            : QStringLiteral("导航中 · 真实定位");
    }
    if (paused_) return QStringLiteral("车辆停止 · GPS 持续定位");
    return QStringLiteral("导航中 · %1× · 可拖动图标").arg(multiplier_, 0, 'g', 2);
}

} // namespace p1::ui
