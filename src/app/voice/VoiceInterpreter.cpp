#include "app/voice/VoiceInterpreter.h"

#include <QStringList>

namespace p1::app {
using protocol::VoiceAction;
using protocol::VoiceActionType;
using protocol::VoiceCandidate;
using protocol::VoiceReply;
using protocol::VoiceSpeech;
using Kind = VoiceCommandKind;

namespace {
constexpr double kMaxKm = 100, kSamePlaceM = 5;

// “这里/当前位置/我的位置”指当前位置，而不是兴趣点。
bool meansHere(const QString& place) {
    static const QStringList words{QStringLiteral("这里"), QStringLiteral("这儿"), QStringLiteral("当前位置"), QStringLiteral("我的位置"),
                                   QStringLiteral("我这里"), QStringLiteral("现在的位置"), QStringLiteral("我现在的位置")};
    return words.contains(place);
}

class Interpreter {
public:
    Interpreter(const VoiceSituation& s, const VoicePlaceLookup& p) : s_(s), places_(p) {}
    VoiceReply reply;

    void say(const QString& text, bool urgent = false) { reply.speech = VoiceSpeech{text, urgent}; }
    void act(VoiceActionType type, bool on = false, const QString& text = {}) { reply.actions.append({type, -1, text, on}); }
    void act(VoiceActionType type, const VoiceCandidate& at) {
        reply.candidates.append(at);
        reply.actions.append({type, int(reply.candidates.size()) - 1, {}, false});
    }
    // 先问 prompt；question 是要播报的问题，done 是同意后播报的话。
    void confirm(const QString& prompt, const QString& question, const QString& done) {
        reply.needsConfirmation = true;
        reply.confirmationPrompt = prompt;
        say(question);
        reply.speechOnConfirm = VoiceSpeech{done, false};
    }

    void setStart(const VoiceCandidate& at, const QString& detail) {
        if (s_.navigating) return say(QStringLiteral("导航中不能修改起点，请先说“停止导航”"), true);
        act(VoiceActionType::SetStart, at);
        const bool plan = s_.destination && s_.mapOpen;
        if (plan) act(VoiceActionType::PlanRoute);
        say(QStringLiteral("已将%1设为起点%2%3").arg(at.name, detail, plan ? QStringLiteral("，正在规划路线") : QString()));
    }

    void setDestination(const VoiceCandidate& at, const QString& detail, bool navigate) {
        const auto same = [&] { return data::poiDistanceMeters(s_.destination->y(), s_.destination->x(), at.at.y(), at.at.x()) < kSamePlaceM; };
        const bool replacing = s_.destination && !same();
        act(VoiceActionType::SetDestination, at);
        bool haveStart = s_.start.has_value(), urgent = false;
        if (!haveStart && !s_.navigating && s_.position) {  // 没有起点但知道当前位置：从当前位置出发
            act(VoiceActionType::SetStart, VoiceCandidate{QStringLiteral("我的位置"), QStringLiteral("当前位置"), *s_.position, {}});
            haveStart = true;
        }
        QString done;
        if (!s_.mapOpen) {
            done = QStringLiteral("已将%1设为终点，请先加载地图").arg(at.name);
            urgent = true;
        } else if (s_.navigating) {
            act(VoiceActionType::NavigationAction, false, QStringLiteral("reroute"));
            done = replacing ? QStringLiteral("目的地改为%1%2，正在重新规划路线").arg(at.name, detail) : QStringLiteral("正在重新规划去%1的路线").arg(at.name);
        } else if (!haveStart) {
            done = QStringLiteral("已将%1设为终点%2。请设置起点，或说“定位我的位置”").arg(at.name, detail);
        } else if (navigate) {
            act(VoiceActionType::StartNavigation);
            done = QStringLiteral("正在规划去%1的路线并开始导航%2").arg(at.name, detail);
        } else {
            act(VoiceActionType::PlanRoute);
            done = QStringLiteral("已将%1设为目的地%2，正在规划路线，说“开始导航”即可出发").arg(at.name, detail);
        }
        if (replacing) confirm(QStringLiteral("要把目的地改为%1吗？").arg(at.name), QStringLiteral("找到%1%2。要把目的地改为这里吗？").arg(at.name, detail), done);
        else say(done, urgent);
    }

    void place(const QString& spoken, bool start, bool navigate, bool nearestOnly, const std::optional<VoiceCandidate>& favorite) {
        const QString place = spoken.trimmed();
        const auto use = [&](const VoiceCandidate& at, const QString& detail) { start ? setStart(at, detail) : setDestination(at, detail, navigate); };
        if (place.isEmpty()) return say(QStringLiteral("没有听清地点名称"), true);
        if (!nearestOnly && meansHere(place)) {
            if (s_.position) return use({QStringLiteral("我的位置"), QStringLiteral("当前位置"), *s_.position, {}}, {});
            if (start) return locate();
            return say(QStringLiteral("还没有你的位置，可以说“定位我的位置”"), true);
        }
        if (!nearestOnly && favorite) return use(*favorite, QStringLiteral("（收藏）"));
        if (!s_.mapOpen) return say(QStringLiteral("请先加载地图，再查找%1").arg(place), true);
        if (!places_.unavailable.isEmpty()) return say(QStringLiteral("无法查找%1：%2").arg(place, places_.unavailable), true);
        // 参照位置：当前位置 → 起点 →（不是“最近的”时）地图中心。
        const auto origin = s_.position ? s_.position : s_.start ? s_.start : nearestOnly ? std::nullopt : s_.viewCenter;
        const QString originLabel = s_.position ? QStringLiteral("当前位置") : s_.start ? QStringLiteral("起点") : QStringLiteral("地图中心");
        if (!origin) return say(QStringLiteral("要查找最近的%1，请先设置起点，或说“定位我的位置”").arg(place), true);
        const auto hit = places_.nearest(place, *origin);
        if (!hit)
            return say(nearestOnly ? QStringLiteral("附近 100 公里内没有找到%1").arg(place) : QStringLiteral("没有找到%1，可以换个说法，或先收藏这个地点").arg(place), true);
        const QString name = nearestOnly && hit->name == hit->kindLabel ? QStringLiteral("最近的") + hit->name : hit->name;
        use({name, hit->kindLabel, hit->geo, hit->distanceM}, QStringLiteral("，距%1%2").arg(originLabel, spokenDistance(hit->distanceM)));
    }

    void locate() {
        if (!s_.mapOpen) return say(QStringLiteral("请先加载地图，再定位你的位置"), true);
        if (s_.navigating) return say(QStringLiteral("导航中，车辆位置就是当前出发点"));
        act(VoiceActionType::LocateMe, true);
        say(QStringLiteral("正在定位你的位置"));
    }

    void whereAmI() {
        const auto here = s_.position ? s_.position : s_.start;
        const QString who = s_.position ? QStringLiteral("你") : QStringLiteral("起点");
        if (!here) return say(QStringLiteral("还没有你的位置，可以说“定位我的位置”"), true);
        if (!s_.mapOpen || !places_.unavailable.isEmpty())
            return say(QStringLiteral("%1在北纬%2度、东经%3度").arg(who).arg(here->y(), 0, 'f', 4).arg(here->x(), 0, 'f', 4));
        const auto hit = places_.around(*here);
        say(hit ? QStringLiteral("%1在%2附近，相距%3").arg(who, hit->name, spokenDistance(hit->distanceM)) : QStringLiteral("%1附近一公里内没有已命名的地点").arg(who));
    }

    void navigation(const char* action, bool possible, const QString& done, const QString& refused) {
        if (!possible) return say(refused, true);
        act(VoiceActionType::NavigationAction, false, QLatin1String(action));
        say(done);
    }

    void run(const VoiceCommand& c, const std::optional<VoiceCandidate>& favorite) {
        switch (c.kind) {
        case Kind::None: say(QStringLiteral("没有听懂“%1”，可以说“开始导航”“导航到公司”“放大”").arg(c.heard.trimmed())); break;
        case Kind::NavigateTo: place(c.argument, false, true, false, favorite); break;
        case Kind::SetDestination: place(c.argument, false, false, false, favorite); break;
        case Kind::SetStart: place(c.argument, true, false, false, favorite); break;
        case Kind::FindNearby: place(c.argument, false, false, true, {}); break;
        case Kind::NavigateToNearby: place(c.argument, false, true, true, {}); break;
        case Kind::SetStartToMyLocation: locate(); break;
        case Kind::WhereAmI: whereAmI(); break;
        case Kind::StartNavigation:
            if (!s_.mapOpen || !s_.start || !s_.destination) say(QStringLiteral("请先在地图上设置起点和终点"), true);
            else act(VoiceActionType::StartNavigation);  // 开始后由导航自己播报“开始导航，全程…”
            break;
        case Kind::Reroute:
            navigation("reroute", s_.mapOpen && s_.destination && (s_.navigating || s_.start), QStringLiteral("正在重新规划路线"), QStringLiteral("当前没有可以重新规划的路线"));
            break;
        case Kind::ClearRoute:
            if (s_.navigating) { say(QStringLiteral("导航中不能清除路线，请先说“停止导航”"), true); break; }
            if (!s_.start && !s_.destination) { say(QStringLiteral("当前没有需要清除的路线")); break; }
            act(VoiceActionType::ClearRoute);
            confirm(QStringLiteral("要清除起终点和路线吗？"), QStringLiteral("要清除起终点和路线吗？"), QStringLiteral("已清除起终点与路线"));
            break;
        case Kind::DrivingMode:
        case Kind::GeneralMode: {
            const bool driving = c.kind == Kind::DrivingMode;
            act(VoiceActionType::SetRouteMode, driving);
            const QString mode = driving ? QStringLiteral("行车模式") : QStringLiteral("一般模式");
            say(QStringLiteral("已切换到%1%2").arg(mode, s_.navigating ? QStringLiteral("，下次规划路线时生效")
                                                       : s_.start && s_.destination ? QStringLiteral("，正在按新模式重新规划") : QString()));
            break;
        }
        // 以下通常由客户端直接执行，不经过这里；其他客户端也可以交给服务端理解。
        case Kind::PauseNavigation:
            navigation("pause", s_.navigating && !s_.paused, QStringLiteral("导航已暂停"), QStringLiteral("当前无法暂停导航"));
            break;
        case Kind::ResumeNavigation:
            navigation("resume", s_.navigating && s_.paused, QStringLiteral("继续导航"), QStringLiteral("当前没有暂停的导航"));
            break;
        case Kind::StopNavigation:
            navigation("stop", s_.navigating, QStringLiteral("导航已结束"), QStringLiteral("当前没有进行中的导航"));
            break;
        case Kind::AskRemaining:
            if (s_.navigating) act(VoiceActionType::SpeakRemaining);
            else say(QStringLiteral("当前没有进行中的导航"), true);
            break;
        case Kind::ZoomIn:
        case Kind::ZoomOut: act(VoiceActionType::Zoom, c.kind == Kind::ZoomIn); break;
        case Kind::VoiceGuidanceOn:
        case Kind::VoiceGuidanceOff: {
            const bool on = c.kind == Kind::VoiceGuidanceOn;
            act(VoiceActionType::SetVoiceGuidance, on);
            say(on ? QStringLiteral("语音播报已打开") : QStringLiteral("语音播报已关闭"), !on);
            break;
        }
        case Kind::DarkTheme:
        case Kind::LightTheme: {
            const bool dark = c.kind == Kind::DarkTheme;
            act(VoiceActionType::SetTheme, dark);
            say(dark ? QStringLiteral("已切换到深色主题") : QStringLiteral("已切换到浅色主题"));
            break;
        }
        case Kind::RouteOverview:
            if (s_.start && s_.destination) act(VoiceActionType::ShowRouteOverview);
            else say(QStringLiteral("当前没有路线"));
            break;
        case Kind::SaveFavorite:
            if (s_.position || s_.start) act(VoiceActionType::SaveFavorite, false, c.argument.trimmed());
            else say(QStringLiteral("还没有可以收藏的位置，请先定位或设置起点"), true);
            break;
        }
    }

private:
    const VoiceSituation& s_;
    const VoicePlaceLookup& places_;
};

}  // namespace

VoicePlaceLookup placesIn(const QString& cachePath, const std::shared_ptr<std::atomic_bool>& cancelled) {
    return {{}, [cachePath, cancelled](const QString& spoken, QPointF origin) { return findNearestPlace(cachePath, spoken, origin, kMaxKm, cancelled); },
            [cachePath, cancelled](QPointF origin) { return nearestNamedPlace(cachePath, origin, 1000, cancelled); }};
}

bool mayNameFavorite(VoiceCommandKind kind) { return kind == Kind::NavigateTo || kind == Kind::SetDestination || kind == Kind::SetStart; }

VoiceReply interpretVoiceCommand(const VoiceCommand& command, const VoiceSituation& situation, const VoicePlaceLookup& places,
                                 const std::optional<VoiceCandidate>& favorite) {
    Interpreter run(situation, places);
    run.reply.understood = command.kind != Kind::None;
    run.reply.intent = voiceIntentId(command.kind);
    run.reply.intentName = voiceCommandName(command.kind);
    run.reply.argument = command.argument;
    run.run(command, favorite);
    return run.reply;
}

}  // namespace p1::app
