#include "app/voice/VoiceNavigationBridge.h"

#include "app/voice/VoiceInterpreter.h"
#include "app/voice/VoiceService.h"
#include "contracts/NavigationController.h"

#include <algorithm>
#include <cmath>

namespace p1::app {

using namespace p1::contracts;

VoiceNavigationBridge::VoiceNavigationBridge(VoiceService* voice, QObject* parent) : QObject(parent), voice_(voice) {
    qRegisterMetaType<p1::app::VoiceCommand>("p1::app::VoiceCommand");
    connect(voice_, &VoiceService::listenResult, this,
            [this](std::uint64_t, const QString&, float, const QStringList& candidates) { handleRecognized(candidates); });
}

void VoiceNavigationBridge::attach(NavigationController* c) {
    detach();
    controller_ = c;
    if (!c) return;
    connect(c, &NavigationController::guidanceUpdated, this, &VoiceNavigationBridge::onGuidance);
    connect(c, &NavigationController::navigationEventOccurred, this, &VoiceNavigationBridge::onEvent);
}

void VoiceNavigationBridge::detach() {
    if (controller_) disconnect(controller_, nullptr, this, nullptr);
    controller_ = nullptr;
    lastGuidanceIndex_.reset();
}

void VoiceNavigationBridge::setGuidanceEnabled(bool enabled) {
    if (guidanceEnabled_ == enabled) return;
    guidanceEnabled_ = enabled;
    if (!enabled) voice_->cancel(0);
}

void VoiceNavigationBridge::say(const QString& text, bool urgent) {
    if (text.isEmpty() || !guidanceEnabled_) return;
    if (voice_->speak(text, urgent)) emit announcement(text);
}

void VoiceNavigationBridge::onGuidance(const GuidanceInstruction& g) {
    if (controller_ && controller_->navigationId() != lastNavigationId_) {
        lastNavigationId_ = controller_->navigationId();
        lastGuidanceIndex_.reset();
    }
    if (lastGuidanceIndex_ && *lastGuidanceIndex_ == g.index) return;  // 同一条引导只播一次
    if (controller_ && controller_->paused()) return;                    // 暂停时不推进播报
    lastGuidanceIndex_ = g.index;
    say(guidanceSpeech(g), g.kind == GuidanceKind::ArriveDestination);
}

void VoiceNavigationBridge::onEvent(const NavigationEvent& e) {
    switch (e.kind) {
    case NavigationEventKind::OffRouteDetected: say(QStringLiteral("您已偏离路线，正在重新规划"), true); break;
    case NavigationEventKind::RouteUpdated:
        lastGuidanceIndex_.reset();  // 重算后新路线自身的序号重新开始
        say(QStringLiteral("已为您重新规划路线"), false);
        break;
    case NavigationEventKind::Arrived: say(QStringLiteral("您已到达目的地，本次导航结束"), true); break;
    case NavigationEventKind::NavigationAborted: say(QStringLiteral("导航已中止，") + e.reason, true); break;
    case NavigationEventKind::NavigationPaused: say(QStringLiteral("导航已暂停"), true); break;
    case NavigationEventKind::NavigationResumed: say(QStringLiteral("继续导航"), false); break;
    case NavigationEventKind::NavigationStopped:
        lastGuidanceIndex_.reset();
        voice_->cancel(0);
        break;
    default: break;
    }
}

void VoiceNavigationBridge::answerRemaining() {
    if (!controller_) { say(QStringLiteral("当前没有进行中的导航"), true); return; }
    const NavigationSnapshot s = controller_->snapshot();
    if (!s.remainingDistanceM) { say(QStringLiteral("当前没有进行中的导航"), true); return; }
    const double m = *s.remainingDistanceM;
    QString text = m >= 1000 ? QStringLiteral("距离目的地还有%1公里").arg(QString::number(m / 1000.0, 'f', 1))
                             : QStringLiteral("距离目的地还有%1米").arg(static_cast<int>(std::lround(m / 10) * 10));
    if (s.remainingDurationSec) text += QStringLiteral("，预计%1分钟").arg(std::max(1, int(std::lround(*s.remainingDurationSec / 60))));
    // 询问的回答不受“关闭语音播报”限制。
    if (voice_->speak(text, true)) emit announcement(text);
}

void VoiceNavigationBridge::control(VoiceCommandKind kind) {
    switch (kind) {
    case VoiceCommandKind::PauseNavigation:
        if (!controller_ || !controller_->pause()) say(QStringLiteral("当前无法暂停导航"), true);
        break;
    case VoiceCommandKind::ResumeNavigation:
        if (!controller_ || !controller_->resume()) say(QStringLiteral("当前没有暂停的导航"), true);
        break;
    case VoiceCommandKind::StopNavigation:
        if (controller_ && controller_->status() != NavigationStatus::Idle) {
            controller_->stop();
            say(QStringLiteral("导航已结束"), true);
        } else {
            say(QStringLiteral("当前没有进行中的导航"), true);
        }
        break;
    case VoiceCommandKind::AskRemaining: answerRemaining(); break;
    default: break;
    }
}

VoiceCommand VoiceNavigationBridge::handleRecognized(const QStringList& heard) {
    if (awaitingAnswer_) {  // 同意只看最可信的候选，拒绝看全部
        const bool yes = parseVoiceAnswer(heard.value(0)) == VoiceAnswer::Yes;
        if (yes || std::any_of(heard.begin(), heard.end(), [](const QString& t) { return parseVoiceAnswer(t) == VoiceAnswer::No; })) {
            emit answered(yes);
            return {VoiceCommandKind::None, {}, heard.value(0)};
        }
    }
    const VoiceCommand c = chooseVoiceCommand(heard);
    emit commandRecognized(c);
    switch (c.kind) {
    case VoiceCommandKind::PauseNavigation:
    case VoiceCommandKind::ResumeNavigation:
    case VoiceCommandKind::StopNavigation:
    case VoiceCommandKind::AskRemaining: control(c.kind); break;
    case VoiceCommandKind::ZoomIn: emit zoomRequested(true); break;
    case VoiceCommandKind::ZoomOut: emit zoomRequested(false); break;
    case VoiceCommandKind::VoiceGuidanceOn:
        setGuidanceEnabled(true);
        say(QStringLiteral("语音播报已打开"), false);
        break;
    case VoiceCommandKind::VoiceGuidanceOff:
        voice_->speak(QStringLiteral("语音播报已关闭"), true);
        guidanceEnabled_ = false;
        break;
    default:
        if (!c.heard.trimmed().isEmpty()) emit applicationCommandRequested(c);
        break;
    }
    return c;
}

}  // namespace p1::app
