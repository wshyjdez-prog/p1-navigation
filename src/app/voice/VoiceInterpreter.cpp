#include "app/voice/VoiceInterpreter.h"

#include "app/voice/VoiceSound.h"

namespace p1::app {
using protocol::VoiceActionType;
using protocol::VoiceCandidate;
using protocol::VoiceReply;
using protocol::VoiceSpeech;
using Kind = VoiceCommandKind;

// “这里/当前位置/我的位置”指当前位置，而不是兴趣点。
bool meansHere(const QString& place) {
    static const QStringList words{QStringLiteral("这里"), QStringLiteral("这儿"), QStringLiteral("当前位置"), QStringLiteral("我的位置"),
                                   QStringLiteral("我这里"), QStringLiteral("现在的位置"), QStringLiteral("我现在的位置")};
    return words.contains(place);
}

namespace {
constexpr double kMaxKm = 100, kSamePlaceM = 5;

bool nearestOnly(Kind kind) { return kind == Kind::FindNearby || kind == Kind::NavigateToNearby; }
bool namesPlace(Kind kind) { return nearestOnly(kind) || mayNameFavorite(kind); }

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

    // 参照位置：当前位置 → 起点 →（不是“最近的”时）地图中心。
    std::optional<QPointF> origin(bool nearest) const { return s_.position ? s_.position : s_.start ? s_.start : nearest ? std::nullopt : s_.viewCenter; }
    QString distance(const PlaceHit& hit) const {
        const QString from = s_.position ? QStringLiteral("当前位置") : s_.start ? QStringLiteral("起点") : QStringLiteral("地图中心");
        return QStringLiteral("，距%1%2").arg(from, spokenDistance(hit.distanceM));
    }

    // 见头文件的 interpretHeard()。找到的地点放在 found_，不确定时 sure_ 为 false。
    VoiceCommand choose(const QStringList& heard) {
        const auto first = chooseVoiceCommand(heard);
        const auto searchable = [&](const VoiceCommand& c) {
            return namesPlace(c.kind) && s_.mapOpen && places_.unavailable.isEmpty() && origin(nearestOnly(c.kind)) && !(mayNameFavorite(c.kind) && meansHere(c.argument.trimmed()));
        };
        if (!searchable(first)) return first;
        QVector<VoiceCommand> commands{first};
        for (const auto& text : heard)
            if (auto c = parseVoiceCommand(repairHeard(text)); text != first.heard && searchable(c)) { c.heard = text; commands.append(c); }
        // 与第一个候选说的是同一件事、地点读音也相同，就不必再问。
        const auto agrees = [&](const VoiceCommand& c, const QString& place) { return first.heard == heard.first() && c.kind == first.kind && soundsSame(first.argument, place); };
        const auto pick = [&](const VoiceCommand& c, const PlaceHit& hit) {
            found_ = hit;
            sure_ = c.heard == heard.first() || agrees(c, c.argument) || soundsSame(heard.first(), c.heard);
            return c;
        };
        std::optional<std::pair<VoiceCommand, PlaceHit>> sameKind, similar;
        double top = 0;
        for (const auto& c : commands) {
            const auto hit = places_.nearest(c.argument, *origin(nearestOnly(c.kind)));
            if (hit && !hit->substitute) return pick(c, *hit);
            if (hit && nearestOnly(c.kind) && !sameKind) sameKind = {c, *hit};
        }
        for (const auto& c : commands) {
            double similarity = 0;
            if (const auto hit = places_.similar(c.argument, *origin(nearestOnly(c.kind)), &similarity); hit && similarity > top) { similar = {c, *hit}; top = similarity; }
        }
        if (similar) {
            pick(similar->first, similar->second);
            sure_ = agrees(similar->first, similar->second.name);
            return similar->first;
        }
        return sameKind ? pick(sameKind->first, sameKind->second) : first;
    }

    void place(const QString& spoken, bool start, bool navigate, bool nearest, const std::optional<VoiceCandidate>& favorite) {
        const QString place = spoken.trimmed();
        const auto use = [&](const VoiceCandidate& at, const QString& detail) { start ? setStart(at, detail) : setDestination(at, detail, navigate); };
        if (place.isEmpty()) return say(QStringLiteral("没有听清地点名称"), true);
        if (!nearest && meansHere(place)) {
            if (s_.position) return use({QStringLiteral("我的位置"), QStringLiteral("当前位置"), *s_.position, {}}, {});
            if (start) return locate();
            return say(QStringLiteral("还没有你的位置，可以说“定位我的位置”"), true);
        }
        if (!nearest && favorite) return use(*favorite, QStringLiteral("（收藏）"));
        if (!canSearch(place)) return;
        if (!origin(nearest)) return say(QStringLiteral("要查找最近的%1，请先设置起点，或说“定位我的位置”").arg(place), true);
        if (!found_)
            return say(nearest ? QStringLiteral("附近 100 公里内没有找到%1").arg(place) : QStringLiteral("没有找到%1，可以换个说法，或先收藏这个地点").arg(place), true);
        const auto& hit = *found_;
        const QString name = nearest && hit.name == hit.kindLabel ? QStringLiteral("最近的") + hit.name : hit.name;
        use({name, hit.kindLabel, hit.geo, hit.distanceM}, distance(hit));
        if (sure_ || reply.actions.isEmpty() || reply.needsConfirmation) return;
        const QString asked = (start ? QStringLiteral("你是说把%1设为起点吗？") : navigate ? QStringLiteral("你是说导航到%1吗？") : QStringLiteral("你是说把%1设为目的地吗？")).arg(name);
        confirm(asked, asked + distance(hit).mid(1), reply.speech->text);
    }
    // 不能查找地点时说明原因。
    bool canSearch(const QString& place) {
        if (!s_.mapOpen) say(QStringLiteral("请先加载地图，再查找%1").arg(place), true);
        else if (!places_.unavailable.isEmpty()) say(QStringLiteral("无法查找%1：%2").arg(place, places_.unavailable), true);
        else return true;
        return false;
    }

    // “从武汉大学到黄鹤楼”
    void routeBetween(const VoiceCommand& c, const std::optional<VoiceCandidate>& favorite) {
        if (s_.navigating) return say(QStringLiteral("导航中不能修改起点，请先说“停止导航”"), true);
        bool sure = true;
        const auto find = [&](const QString& spoken, const std::optional<QPointF>& from) -> std::optional<VoiceCandidate> {
            if (meansHere(spoken)) {
                if (s_.position) return VoiceCandidate{QStringLiteral("我的位置"), QStringLiteral("当前位置"), *s_.position, {}};
                say(QStringLiteral("还没有你的位置，可以说“定位我的位置”"), true);
                return std::nullopt;
            }
            if (!canSearch(spoken)) return std::nullopt;
            auto hit = from ? places_.nearest(spoken, *from) : std::nullopt;
            if (from && (!hit || hit->substitute)) {
                hit = places_.similar(spoken, *from, nullptr);
                sure = sure && hit && soundsSame(spoken, hit->name);
            }
            if (!hit) say(QStringLiteral("没有找到%1，可以换个说法，或先收藏这个地点").arg(spoken), true);
            return hit ? std::optional(VoiceCandidate{hit->name, hit->kindLabel, hit->geo, hit->distanceM}) : std::nullopt;
        };
        const auto start = find(c.argument, origin(false));
        const auto end = !start ? std::nullopt : favorite ? favorite : find(c.destination, start->at);
        if (!start || !end) return;
        act(VoiceActionType::SetStart, *start);
        act(VoiceActionType::SetDestination, *end);
        act(VoiceActionType::PlanRoute);
        const QString done = QStringLiteral("正在规划从%1到%2的路线，说“开始导航”即可出发").arg(start->name, end->name);
        const QString asked = QStringLiteral("要规划从%1到%2的路线吗？").arg(start->name, end->name);
        const bool replacing = s_.destination && data::poiDistanceMeters(s_.destination->y(), s_.destination->x(), end->at.y(), end->at.x()) >= kSamePlaceM;
        if (sure && !replacing) say(done);
        else confirm(asked, asked, done);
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
        case Kind::RouteBetween: routeBetween(c, favorite); break;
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
    std::optional<PlaceHit> found_;
    bool sure_ = true;
};

}  // namespace

VoicePlaceLookup placesIn(const QString& cachePath, const std::shared_ptr<std::atomic_bool>& cancelled) {
    return {{}, [cachePath, cancelled](const QString& spoken, QPointF origin) { return findNearestPlace(cachePath, spoken, origin, kMaxKm, cancelled); },
            [cachePath, cancelled](const QString& spoken, QPointF origin, double* similarity) {
                return spoken.trimmed().size() < 2 ? std::nullopt : PlaceNames::of(cachePath, cancelled)->similar(spoken, origin, kMaxKm, similarity);
            },
            [cachePath, cancelled](QPointF origin) { return nearestNamedPlace(cachePath, origin, 1000, cancelled); }};
}

bool mayNameFavorite(VoiceCommandKind kind) { return kind == Kind::NavigateTo || kind == Kind::SetDestination || kind == Kind::SetStart; }

VoiceCommand chooseVoiceCommand(const QStringList& heard) {
    VoiceCommand chosen;
    if (heard.isEmpty()) return chosen;
    const auto take = [&](const QString& text, const QString& meaning) {
        if (chosen.kind == Kind::None) chosen = parseVoiceCommand(meaning);
        else return;
        chosen.heard = text;
    };
    if (!isNegated(heard.first())) {
        for (const auto& text : heard) take(text, repairHeard(text));
        if (chosen.kind == Kind::None) for (const auto& text : heard) if (const auto phrase = closestPhrase(text)) take(text, *phrase);
    }
    if (chosen.kind == Kind::None) chosen.heard = heard.first();
    chosen.candidates = heard;
    return chosen;
}

namespace {
VoiceReply answer(Interpreter& run, const VoiceCommand& command, const std::optional<VoiceCandidate>& favorite) {
    run.reply.understood = command.kind != Kind::None;
    run.reply.intent = voiceIntentId(command.kind);
    run.reply.intentName = voiceCommandName(command.kind);
    run.reply.argument = command.argument;
    run.run(command, favorite);
    return run.reply;
}
}  // namespace

VoiceReply interpretHeard(const QStringList& heard, const VoiceSituation& situation, const VoicePlaceLookup& places) {
    Interpreter run(situation, places);
    return answer(run, run.choose(heard), {});
}

VoiceReply interpretVoiceCommand(const VoiceCommand& command, const VoiceSituation& situation, const std::optional<VoiceCandidate>& favorite) {
    const VoicePlaceLookup none;
    Interpreter run(situation, none);
    return answer(run, command, favorite);
}

}  // namespace p1::app
