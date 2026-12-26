#include "app/voice/VoiceCommands.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <cmath>

namespace p1::app {

using namespace p1::contracts;

namespace {
using Kind = VoiceCommandKind;

// Whisper 偶尔输出繁体；只转换指令中出现的字。每两个字一组：繁体、简体。
const QString kTraditional = QStringLiteral(
    "導导開开啟启繼继續续規规劃划縮缩語语關关閉闭還还遠远線线圖图暫暂單单結结東东這这裡里際际幾几點点達达報报從从"
    "啓启說说車车場场離离設设終终覽览間间淺浅處处園园館馆醫医樂乐層层區区後后邊边聽听嗎吗麼么漢汉學学");
const QString kIgnored = QStringLiteral("[\\s，。！？、,.!?；;：:“”\"']");
const QStringList kPrefixes{QStringLiteral("请帮我"), QStringLiteral("帮我"), QStringLiteral("请你"), QStringLiteral("请"),
                            QStringLiteral("麻烦"), QStringLiteral("我要"), QStringLiteral("我想")};
const QStringList kHere{QStringLiteral("我的位置"), QStringLiteral("当前位置"), QStringLiteral("这里"), QStringLiteral("这儿"), QStringLiteral("我这"),
                        QStringLiteral("我现在的位置"), QStringLiteral("现在的位置"), QStringLiteral("本地")};
constexpr int kHereMaxLength = 7;
// “确认”放在最前面，也用于提示：合成语音测试中 Vosk 听对 20/20，“确定”只有 16/20。
const QStringList kYes{QStringLiteral("确认"), QStringLiteral("确定"), QStringLiteral("是"), QStringLiteral("是的"), QStringLiteral("好"), QStringLiteral("好的"),
                       QStringLiteral("可以"), QStringLiteral("行"), QStringLiteral("对"), QStringLiteral("对的"), QStringLiteral("没错")};
const QStringList kNo{QStringLiteral("取消"), QStringLiteral("不"), QStringLiteral("不是"), QStringLiteral("不要"), QStringLiteral("不用"), QStringLiteral("不用了"),
                      QStringLiteral("不行"), QStringLiteral("算了"), QStringLiteral("别")};

const QString kNegated = QStringLiteral("^(?:先|千万|你)?(?:不要|不用|不想|不能|不许|别(?!说话|墅|克|人)).{2,}$");
const QStringList kPhrases{"开始导航", "停止导航", "结束导航", "取消导航", "暂停导航", "继续导航", "重新规划路线", "换一条路", "还有多远", "还要多久", "几点到达",
    "放大地图", "缩小地图", "关闭语音播报", "打开语音播报", "静音", "定位我的位置", "从这里出发", "我在哪", "我现在在哪里", "收藏当前位置", "清除路线", "清空起终点", "路线总览", "查看全程",
    "行车模式", "一般模式", "夜间模式", "深色模式", "白天模式", "浅色主题", "放大一点", "缩小一点", "暂停一下", "切换浅色主题", "切换深色主题",
    "最近的停车场", "最近的加油站", "最近的医院", "附近的厕所", "导航到最近的加油站", "导航到{}", "我想去{}", "终点设为{}", "{}在哪", "从{}出发"};

// 一条规则：anyOf 任何一个词出现，或整句等于 equals 中的一个，或匹配 pattern。
// 参数取 pattern 中第一个非空分组。
struct Rule {
    Kind kind;
    QStringList anyOf, equals;
    QString pattern;
    bool hasArgument = false;
    // 参数是“这里”“我的位置”一类时：改为这个指令，并且不带参数。
    Kind whenHere = Kind::None;
    QRegularExpression expression;
    bool hasDestination = false;  // 第一个分组是起点，第二个是终点
};

QStringList words(const char* text) { return QString::fromUtf8(text).split(QLatin1Char(' ')); }
Rule contains(Kind kind, const char* anyOf) { return {kind, words(anyOf), {}, {}, false, Kind::None, {}, false}; }
Rule matches(Kind kind, const char* pattern, Kind whenHere = Kind::None) {
    const QString p = QString::fromUtf8(pattern);
    return {kind, {}, {}, p, true, whenHere, QRegularExpression(p), false};
}
Rule between(Kind kind, const char* pattern) {
    Rule r = matches(kind, pattern);
    r.hasDestination = true;
    return r;
}
// 只在短句里算数的词：长句里出现“出发”多半是在聊天。
Rule shortly(Kind kind, const char* pattern) {
    Rule r = matches(kind, pattern);
    r.hasArgument = false;
    return r;
}

// 顺序从具体到一般：“关闭语音播报”不能被当成“停止导航”，“继续导航”不能被当成“开始导航”。
const QVector<Rule>& rules() {
    static const QVector<Rule> table = [] {
        QVector<Rule> r{
            contains(Kind::VoiceGuidanceOff, "关闭语音 关掉语音 关闭播报 静音 别说话"),
            contains(Kind::VoiceGuidanceOn, "打开语音 开启语音 打开播报 开启播报"),
            contains(Kind::Reroute, "重新规划 重新计算 重新导航 换条路 换一条路 重算"),
            contains(Kind::WhereAmI, "我在哪 我现在在哪 这是哪 现在在哪 当前在哪 我在什么地方"),
            contains(Kind::SetStartToMyLocation, "定位我的位置 定位当前位置 定位我 定位起点 定位一下我 以我的位置为起点 我的位置作为起点"),
            between(Kind::RouteBetween, "^从(?!来没|来不|来都|小到大|小就|前有|此)(.+?)(?:出发)?(?:导航|开车)?(?:到|去|前往)(.+?)(?:怎么走|的路线|有多远|要多久)?$"),
            matches(Kind::SetStart,
                    "^(?:把)?(?:起点|出发点|出发地)(?:设为|设置为|设置成|设成|改为|改成|定为|是|为|在)(.+)$|^设置?起点(?:为)?(.+)$|^从(.+?)出发$|^把(.+?)(?:设为|设置为|设成|作为|当作)起点$",
                    Kind::SetStartToMyLocation),
            matches(Kind::SetDestination,
                    "^(?:把)?(?:终点|目的地)(?:设为|设置为|设置成|设成|改为|改成|定为|是|为|在)(.+)$|^设置?(?:终点|目的地)(?:为)?(.+)$|^把(.+?)(?:设为|设置为|设成|作为|当作)(?:终点|目的地)$"),
            matches(Kind::SaveFavorite, "^(?:把)?(?:这里|这儿|这个地方|这个位置|当前位置|现在的位置|我的位置)?(?:收藏|保存)(?:为|成|叫做|叫|到)?(.*)$", Kind::SaveFavorite),
            contains(Kind::ClearRoute, "清除路线 清空路线 删除路线 取消路线 清除起终点 清空起终点 清除起点和终点 重置路线"),
            contains(Kind::RouteOverview, "路线总览 全程总览 查看路线 显示路线 看全程 全程概览 路线全览 全览 查看全程"),
            contains(Kind::DrivingMode, "行车模式 驾车模式 开车模式 汽车模式 机动车模式"),
            contains(Kind::GeneralMode, "一般模式 普通模式 步行模式 所有道路"),
            contains(Kind::DarkTheme, "深色模式 夜间模式 暗色模式 深色主题 黑色主题 夜间主题"),
            contains(Kind::LightTheme, "浅色模式 白天模式 日间模式 浅色主题 亮色模式 白色主题"),
            matches(Kind::FindNearby, "^(?:这)?附近(?:有没有|有什么|有哪些|有)(.+?)(?:吗|么)?$"),
            // “定位/找/去 + 最近/附近 + 地点”；以导航动词开头时同时开始导航。
            matches(Kind::NavigateToNearby,
                    "^(?:导航到|导航去|带我去|带我到|开车去|开到|前往|去|到)(?:定位到?|找找|找到|找|查找|搜索|搜|查询|查|看看|显示)?(?:一下)?"
                    "(?:离我|离这里|离当前位置)?(?:最近|最近的地方|附近|就近|周边)(?:的)?(?:一个|一家|一处)?(.+?)(?:在哪里|在哪儿|在哪|是哪个|是哪家)?$"),
            matches(Kind::FindNearby,
                    "^(?:定位到?|找找|找到|找|查找|搜索|搜|查询|查|看看|显示)?(?:一下)?"
                    "(?:离我|离这里|离当前位置)?(?:最近|最近的地方|附近|就近|周边)(?:的)?(?:一个|一家|一处)?(.+?)(?:在哪里|在哪儿|在哪|是哪个|是哪家)?$"),
            contains(Kind::PauseNavigation, "暂停"),
            contains(Kind::ResumeNavigation, "继续导航 恢复导航 继续"),
            contains(Kind::StopNavigation, "停止导航 结束导航 退出导航 取消导航 停止 结束"),
            contains(Kind::StartNavigation, "开始导航 启动导航"),
            shortly(Kind::StartNavigation, "^(?=.{2,6}$).*(?:出发|开始)"),
            contains(Kind::AskRemaining, "还有多远 多远 还有多久 多久 剩余 几点到 什么时候到 到达时间"),
            contains(Kind::ZoomIn, "放大"),
            contains(Kind::ZoomOut, "缩小"),
            matches(Kind::NavigateTo, "^(?:导航|带我|开车)?(?:到|去|前往)(.+)$"),
            matches(Kind::FindNearby, "^(.+?)(?:在哪里|在哪儿|在哪)$"),  // “停车场在哪”
        };
        // “定位”只在整句就是它时才算；“我的位置设为起点”后面可以再带别的话。
        auto& locate = *std::find_if(r.begin(), r.end(), [](const Rule& rule) { return rule.kind == Kind::SetStartToMyLocation; });
        locate.equals = QStringList{QStringLiteral("定位")};
        const QString before = QStringLiteral("(?:(?!设为起点).)");
        locate.pattern = QStringLiteral("^(?=%1{0,%2}设为起点)%1*(?:%3)%1*设为起点").arg(before).arg(kHereMaxLength).arg(kHere.join(QLatin1Char('|')));
        locate.expression = QRegularExpression(locate.pattern);
        return r;
    }();
    return table;
}

QString normalizeHeard(const QString& text) {
    QString s = text;
    for (int i = 0; i + 1 < kTraditional.size(); i += 2) s.replace(kTraditional[i], kTraditional[i + 1]);
    static const QRegularExpression ignored(kIgnored);
    s.remove(ignored);
    for (const auto& p : kPrefixes) if (s.startsWith(p)) { s = s.mid(p.size()); break; }
    return s;
}

bool containsAny(const QString& s, const QStringList& list) {
    return std::any_of(list.begin(), list.end(), [&](const QString& w) { return s.contains(w); });
}
bool isHere(const QString& w) { return w.size() <= kHereMaxLength && containsAny(w, kHere); }

struct KindInfo { Kind kind; const char* id; const char* name; bool client; };
constexpr KindInfo kKinds[] = {
    {Kind::None, "", "未识别的指令", false},
    {Kind::StartNavigation, "startNavigation", "开始导航", false},
    {Kind::StopNavigation, "stopNavigation", "停止导航", true},
    {Kind::PauseNavigation, "pauseNavigation", "暂停导航", true},
    {Kind::ResumeNavigation, "resumeNavigation", "继续导航", true},
    {Kind::Reroute, "reroute", "重新规划路线", false},
    {Kind::AskRemaining, "askRemaining", "查询剩余距离", true},
    {Kind::ZoomIn, "zoomIn", "放大地图", true},
    {Kind::ZoomOut, "zoomOut", "缩小地图", true},
    {Kind::NavigateTo, "navigateTo", "导航到目的地", false},
    {Kind::VoiceGuidanceOn, "voiceGuidanceOn", "打开语音播报", true},
    {Kind::VoiceGuidanceOff, "voiceGuidanceOff", "关闭语音播报", true},
    {Kind::FindNearby, "findNearby", "查找最近的地点", false},
    {Kind::NavigateToNearby, "navigateToNearby", "导航到最近的地点", false},
    {Kind::SetStart, "setStart", "设置起点", false},
    {Kind::SetDestination, "setDestination", "设置终点", false},
    {Kind::SetStartToMyLocation, "setStartToMyLocation", "定位并设为起点", true},
    {Kind::WhereAmI, "whereAmI", "查询当前位置", false},
    {Kind::SaveFavorite, "saveFavorite", "收藏当前位置", true},
    {Kind::ClearRoute, "clearRoute", "清除路线", false},
    {Kind::RouteOverview, "routeOverview", "路线总览", true},
    {Kind::DrivingMode, "drivingMode", "切换行车模式", false},
    {Kind::GeneralMode, "generalMode", "切换一般模式", false},
    {Kind::DarkTheme, "darkTheme", "切换深色主题", true},
    {Kind::LightTheme, "lightTheme", "切换浅色主题", true},
    {Kind::RouteBetween, "routeBetween", "规划两地之间的路线", false},
};
const KindInfo& info(Kind kind) {
    for (const auto& k : kKinds) if (k.kind == kind) return k;
    return kKinds[0];
}

}  // namespace

VoiceCommand parseVoiceCommand(const QString& text) {
    VoiceCommand c;
    c.heard = text;
    const QString s = normalizeHeard(text);
    if (s.isEmpty() || isNegated(text)) return c;
    for (const auto& rule : rules()) {
        if (containsAny(s, rule.anyOf) || rule.equals.contains(s)) { c.kind = rule.kind; return c; }
        if (rule.pattern.isEmpty()) continue;
        const auto m = rule.expression.match(s);
        if (!m.hasMatch()) continue;
        c.kind = rule.kind;
        if (!rule.hasArgument) return c;
        if (rule.hasDestination) {
            c.argument = m.captured(1);
            c.destination = m.captured(2);
            return c;
        }
        for (int i = 1; i <= m.lastCapturedIndex() && c.argument.isEmpty(); ++i) c.argument = m.captured(i);
        if (rule.whenHere != Kind::None && isHere(c.argument)) { c.kind = rule.whenHere; c.argument.clear(); }
        return c;
    }
    return c;
}

bool isNegated(const QString& text) {
    static const QRegularExpression negated(kNegated);
    return negated.match(normalizeHeard(text)).hasMatch();
}

QStringList voicePhrases() { return kPhrases; }

VoiceAnswer parseVoiceAnswer(const QString& text) {
    const QString s = normalizeHeard(text);
    return kYes.contains(s) ? VoiceAnswer::Yes : kNo.contains(s) ? VoiceAnswer::No : VoiceAnswer::None;
}

QString voiceCommandName(VoiceCommandKind kind) { return QString::fromUtf8(info(kind).name); }
QString voiceIntentId(VoiceCommandKind kind) { return QLatin1String(info(kind).id); }
bool runsOnClient(VoiceCommandKind kind) { return info(kind).client; }

QByteArray voiceRulesJson() {
    QJsonArray list, intents;
    for (const auto& k : kKinds)
        if (k.kind != Kind::None) intents.append(QJsonObject{{"id", k.id}, {"name", QString::fromUtf8(k.name)}, {"runsOnClient", k.client}});
    for (const auto& r : rules()) {
        QJsonObject o{{"intent", voiceIntentId(r.kind)}};
        if (!r.anyOf.isEmpty()) o["anyOf"] = QJsonArray::fromStringList(r.anyOf);
        if (!r.equals.isEmpty()) o["equals"] = QJsonArray::fromStringList(r.equals);
        if (!r.pattern.isEmpty()) o["pattern"] = r.pattern;
        if (r.hasArgument) o["hasArgument"] = true;
        if (r.hasDestination) o["hasDestination"] = true;
        if (r.whenHere != Kind::None) o["intentWhenHere"] = voiceIntentId(r.whenHere);
        list.append(o);
    }
    return QJsonDocument(QJsonObject{
        {"version", 2},
        {"normalize", QJsonObject{{"traditionalToSimplified", kTraditional}, {"remove", kIgnored}, {"removeOnePrefix", QJsonArray::fromStringList(kPrefixes)}}},
        {"here", QJsonObject{{"anyOf", QJsonArray::fromStringList(kHere)}, {"maxLength", kHereMaxLength}}},
        {"negated", kNegated},
        {"phrases", QJsonArray::fromStringList(kPhrases)},
        {"intents", intents},
        {"rules", list},
        {"yes", QJsonArray::fromStringList(kYes)},
        {"no", QJsonArray::fromStringList(kNo)}}).toJson(QJsonDocument::Indented);
}

QString distanceSpeech(double m) {
    if (!std::isfinite(m) || m < 0) return {};
    if (m < 20) return QStringLiteral("即将");
    if (m < 1000) {
        const int step = m < 200 ? 10 : 50;  // 播报取整，避免“前方 287 米”
        const int r = static_cast<int>(std::lround(m / step) * step);
        return QStringLiteral("前方%1米").arg(r);
    }
    const double km = std::round(m / 100.0) / 10.0;
    return QStringLiteral("前方%1公里").arg(QString::number(km, 'f', km == std::floor(km) ? 0 : 1));
}

QString guidanceSpeech(const GuidanceInstruction& g) {
    if (!g.text.trimmed().isEmpty()) {
        // 引导模块已给出完整文本时，只在开头补距离（文本本身已含距离则原样播报）。
        const QString t = g.text.trimmed();
        if (t.contains(QStringLiteral("米")) || t.contains(QStringLiteral("公里")) || g.kind == GuidanceKind::Depart ||
            g.kind == GuidanceKind::ArriveDestination)
            return t;
        const QString d = distanceSpeech(g.distanceToManeuverM);
        return d.isEmpty() ? t : d + t;
    }
    QString action;
    switch (g.kind) {
    case GuidanceKind::Depart: return QStringLiteral("开始导航，请沿当前道路行驶");
    case GuidanceKind::ArriveDestination: return QStringLiteral("您已到达目的地，本次导航结束");
    case GuidanceKind::ContinueStraight: action = QStringLiteral("继续直行"); break;
    case GuidanceKind::TurnLeft: action = QStringLiteral("左转"); break;
    case GuidanceKind::TurnRight: action = QStringLiteral("右转"); break;
    case GuidanceKind::SlightLeft: action = QStringLiteral("稍向左转"); break;
    case GuidanceKind::SlightRight: action = QStringLiteral("稍向右转"); break;
    case GuidanceKind::SharpLeft: action = QStringLiteral("向左急转"); break;
    case GuidanceKind::SharpRight: action = QStringLiteral("向右急转"); break;
    case GuidanceKind::UTurn: action = QStringLiteral("掉头"); break;
    case GuidanceKind::KeepLeft: action = QStringLiteral("靠左行驶"); break;
    case GuidanceKind::KeepRight: action = QStringLiteral("靠右行驶"); break;
    case GuidanceKind::RoundaboutEnter: action = QStringLiteral("进入环岛"); break;
    case GuidanceKind::RoundaboutExit: action = QStringLiteral("驶出环岛"); break;
    case GuidanceKind::Merge: action = QStringLiteral("汇入主路"); break;
    case GuidanceKind::Unknown: return {};
    }
    return distanceSpeech(g.distanceToManeuverM) + action;
}

}  // namespace p1::app
