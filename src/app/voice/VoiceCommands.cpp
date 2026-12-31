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
// 句首的客套话和口头语、句尾的语气词，可以连续去掉几个：“嗯那个麻烦你带我去…好不好”。
// “吧”前面是“酒”“网”等字时是店名；“什么”“怎么”的“么”、“到了吗”的“吗”要留着。
const QString kRemoveStart = QStringLiteral(
    "^(?:嗯+|呃+|啊|哎|诶|喂|那个(?!地方|位置)|你好(?=[请帮我麻带导能]|可[以不])|(?:好的?|行)(?=[那请帮我开去导咱])|那就|那(?=[我帮去导你咱请先])|然后|接下来|直接|"
    "(?:现在|马上|立即|立刻|赶紧)(?=[我去要想带导回开出就停暂继结放缩])|快(?=[带导])|先(?=[去带导找回到暂停])|再(?=[放缩拉去])|就(?=去)|"
    "请问|请你?|麻烦你?|劳驾你?|帮忙|你?帮一?下?我|给我|你?告诉我一?下?|我?想(?:知道|问)一?下?|你?知不?知?道(?=..)|"
    "[你您]?(?:能不能|可不可以|能否)|[你您]?(?:可以|能)(?=[帮带给导送找查告停开结出放缩规请把定关打走])|[你您](?=[帮带给导送告能可把])|"
    "(?:我们|咱们|咱)(?!在|到哪|的|这)|我(?=[去从导](?!年)|现在[去要想]|马上[去要])|我?(?:想要|想|要|得|打算|准备|需要)(?=去(?!不)|到(?!底|时候)|[从导回找查搜看定放缩开出把]))+");
const QString kRemoveEnd = QStringLiteral(
    "(?:谢谢你?您?|多谢|拜托|(?<=..)(?:可以|行|好|对)[吗么嘛不]|(?<=..)(?:好不好|行不行|可不可以)|(?<![酒网茶书啡清])吧|[呢啊呀呗嘛哦啦]|(?<!了)吗|(?<![什怎这那])么)+$");
const QStringList kHere{QStringLiteral("我的位置"), QStringLiteral("当前位置"), QStringLiteral("这里"), QStringLiteral("这儿"), QStringLiteral("我这"),
                        QStringLiteral("我现在的位置"), QStringLiteral("现在的位置"), QStringLiteral("本地")};
constexpr int kHereMaxLength = 7;
// “确认”放在最前面，也用于提示：两个字的回答比一个字的更容易听对。
const QStringList kYes{QStringLiteral("确认"), QStringLiteral("确定"), QStringLiteral("是"), QStringLiteral("是的"), QStringLiteral("好"), QStringLiteral("好的"),
                       QStringLiteral("可以"), QStringLiteral("行"), QStringLiteral("对"), QStringLiteral("对的"), QStringLiteral("没错")};
const QStringList kNo{QStringLiteral("取消"), QStringLiteral("不"), QStringLiteral("不是"), QStringLiteral("不要"), QStringLiteral("不用"), QStringLiteral("不用了"),
                      QStringLiteral("不行"), QStringLiteral("算了"), QStringLiteral("别")};

// “不导航了”“别说话”“不要这条路线了”本身就是指令，不算否定。
const QString kNegated = QStringLiteral(
    "^(?:先|千万|你|可)?(?:不要|不用|不想|不能|不许|不需要|别(?!墅|克|人))"
    "(?!再?导航了?$|去了$|再?(?:说话?|播报?|出声|讲话?|吵|提示)了?$|(?:语音|声音|播报|语音播报)了?$|(?:这条)?路线了$).{2,}$");

// 从句子里取出的地名还要去掉的虚词，至少留一个字：“一下黄鹤楼”“武汉大学那边”“医院看病”。
const QString kPlaceStart = QStringLiteral("^(?:一下|一趟|下(?=最近|附近)|一个|一家|一处|个|(?:离我|离这里?)?(?:最近|附近|周边)的?|那个)+(?=.)");
const QString kPlaceEnd = QStringLiteral(
    "(?<=.)(?:那里|那边|那儿|这边|附近|一趟|一下|看一?看|逛一?逛|逛街|转转|玩一?玩?|走走|上班|上学|看病|买东西|加油|停车|取钱|接人|接个人|坐车)+$");
// 不像地名的话。只用来检查聊天中也常见的说法（“去…”“…在哪”），“导航到…”不检查。
const QString kNotPlace = QStringLiteral(
    "什么|怎|哪|啥|多少|多远|多久|是不是|有没有|行不行|你(?!好|家.)|^您|您[的在好]|(?<![吉其])他|她|它(?!山)|(?<!忘)我(?!家|爱|的位置|这|现在的位置)|咱|自己|别人|"
    "天气|气温|温度|好听|播放|歌曲|的歌|[放听的]音乐|^音乐$|看新闻|^新闻$|电话|短信|发信息|信息$|^快递$|客服|视频|小说|路线|导航(?!定位)|途[中经]|路[经过]|经过|避[免开]|不走|.(?:附近|旁边|周边|周围|那儿|那里|那边)的?.|的(?:房价|价格|价钱|评价|营业时间)$|"
    "^(?:时候|底|处(?!女)|此|死|年|去|过(?!江)|前[走面]?$|前面|后面?$|[左右](?:$|[边转拐手面点])|上[面班网课学]|下[面班课]|那|[的吧]|就|在|找|一[首部集篇支]|洗澡|这(?![里儿]$)|现在(?!的)|(?:今|明|昨)天(?!便利|公司|广场|酒店)|刚才|以前|以后|最近|头$|小$|家了|"
    "[一二三四五六七八九十两半几0-9]+(?:点钟?|点半|月|年|天|次|分钟?|个?小时)(?:$|就|再|多|左右|以?[后前])|睡|玩|叫|查(?:$|一?下|看|天气|资料)|看|听(?![松涛雨])|跳舞|打[电球针开]|写|做|买|吃(?!饭$)|喝|说|讲|开会|妈妈?$|爸爸?$|老[公婆师]$|孩子$|宝宝$|儿子$|女儿$|手机$|钥匙$|人$|事$|药$|对象|问题|办法)|"
    "^不[了去行好用要]|.不(?!动产|大盘|泡茶|夜城)|(?:了|过|着|没|没有|的|得)$|^.{31,}$");
const QStringList kPhrases{"开始导航", "停止导航", "结束导航", "取消导航", "暂停导航", "继续导航", "重新规划路线", "换一条路", "还有多远", "还要多久", "几点到达",
    "放大地图", "缩小地图", "关闭语音播报", "打开语音播报", "静音", "定位我的位置", "从这里出发", "我在哪", "我现在在哪里", "收藏当前位置", "清除路线", "清空起终点", "路线总览", "查看全程",
    "行车模式", "一般模式", "夜间模式", "深色模式", "白天模式", "浅色主题", "放大一点", "缩小一点", "暂停一下", "切换浅色主题", "切换深色主题",
    "最近的停车场", "最近的加油站", "最近的医院", "附近的厕所", "导航到最近的加油站", "导航到{}", "我想去{}", "终点设为{}", "{}在哪", "从{}出发"};

// 一条规则：anyOf 任何一个词出现，或匹配 pattern。参数是 fixed；没有时取 pattern 中第一个非空分组。
struct Rule {
    enum Argument { None, Name, Place, DoubtfulPlace };  // DoubtfulPlace：不像地名时，这条规则不算匹配

    Kind kind;
    QStringList anyOf = {};
    QString pattern = {};
    Argument argument = None;
    // 参数是“这里”“我的位置”一类时：改为这个指令，并且不带参数。
    Kind whenHere = Kind::None;
    bool hasDestination = false;  // 第一个分组是起点，第二个是终点
    QString fixed = {};           // 句子里没有说出的类别：“我要停车”→“停车场”
    QRegularExpression expression = {};
};

// 规则中重复用到的说法，写成 <名称>。
QString expand(QString pattern) {
    static const QVector<QPair<QString, QString>> parts{
        {"<怎么走>", "(?:该|要|得)?(?:怎么|咋|如何)(?:走|去|开|过去|坐车)|走哪条路"},
        {"<多远>", "(?:多远|多久|多长时间|多少(?:公里|千米|路程?|时间|分钟)|几(?:公里|千米|分钟|个?小时))"},
        {"<在哪>", "(?:在|是在|是)(?:哪里|哪儿|哪个?位置|哪条路上?|哪个|哪家|哪|什么地方|什么位置)"},
        {"<哪里>", "(?:哪里|哪儿|哪边|什么地方|在哪里?|哪)"},
        {"<附近>", "(?:这?附近|周边|周围|旁边|身边|四周|前面|这里|这边|这儿|这一带)"},
        {"<去>", "(?:导航(?:到|去|至|前往)?|(?:带|送|领|载)我们?(?:去|到)|(?:出发|开车|开|走|打车)?(?:去|到|前往|往))"},
        {"<找>", "(?:寻找|找到|找找|找|搜索|搜搜|搜|查找|查询|查查|查|看看|看|显示|定位到?)(?:一下|下)?"},
        {"<查>", "(?:(?:规划|查询|查看|查|看看|看|搜索|搜|找|导航)(?:一下|一条|下)*)?"},
        {"<设为>", "(?:设|改|换|定|选)(?:置|定)?(?:为|成|到|在)"},
        {"<起点>", "(?:起点|出发点|出发地|起始点)"},
        {"<终点>", "(?:终点站?|目的地)"},
        {"<这里>", "(?:这里|这儿|此处|(?:这个|这|当前|现在的?|我的)(?:地方|位置|地点))"},
        {"<清除>", "(?:清除|清空|清掉|清了|删除|删掉|删了|取消|去掉|移除)"},
        {"<路线>", "(?:(?:当前|这条|那条|所有|全部|整条|规划的)的?)*(?:路线|起点和终点|起终点|终点|目的地)"},
        {"<播报>", "(?:导航)?(?:(?:语音|声音)(?:播报|提示|导航)?|播报|提示音)"},
        {"<驾车>", "(?:行车|驾车|开车|汽车|机动车)"},
        {"<深色>", "(?:深色|夜间|暗色|黑色|黑夜|夜晚|晚上)"},
        {"<浅色>", "(?:浅色|白天|日间|亮色|白色)"},
        {"<换成>", "(?:(?:把|将)?(?:主题|界面|地图|模式)?(?:切换|切|换|改|调|变)(?:到|成|为))"},
        {"<一点>", "(?:一点儿?|一些|点儿?|些|一下|一级|几级|两级|一倍|到最[大小])"},
        // 常见的一类地点：不带“附近”时，只有说到它们才算找地点（“有加油站吗”，不是“有人吗”）。
        {"<类别>", "[^的]{0,6}(?:站|场|位|桩|医院|诊所|药店|药房|银行|取款机|厕所|洗手间|卫生间|餐厅|饭店|餐馆|饭馆|酒店|宾馆|旅馆|民宿|超市|便利店|商场|购物中心|商店|咖啡[店馆厅]|学校|大学|公园|机场|"
                   "派出所|邮局|图书馆|博物馆|景点|景区|电影院|菜市场|体育馆|服务区|[洗修]车店|理发店|火锅店?|快餐店?|面馆|奶茶店|酒吧|网吧)"},
    };
    for (const auto& [name, words] : parts) pattern.replace(name, words);
    return pattern;
}
QStringList words(const char* text) { return QString::fromUtf8(text).split(QLatin1Char(' ')); }
Rule contains(Kind kind, const char* anyOf) { return {kind, words(anyOf)}; }
Rule matches(Kind kind, const char* pattern, Rule::Argument argument = Rule::None, Kind whenHere = Kind::None) {
    const QString p = expand(QString::fromUtf8(pattern));
    Rule r{kind, {}, p, argument, whenHere};
    r.expression.setPattern(p);
    return r;
}
Rule between(const char* pattern, Rule::Argument argument) {
    Rule r = matches(Kind::RouteBetween, pattern, argument);
    r.hasDestination = true;
    return r;
}
Rule nearby(const char* category, const char* pattern) {
    Rule r = matches(Kind::FindNearby, pattern);
    r.fixed = QString::fromUtf8(category);
    return r;
}
// 只说了要做的事，没有说地点：“我要停车”“哪里可以吃饭”“该加油了”；说“去加油”时同时开始导航。
struct Need { const char *category, *doing; };
constexpr Need kNeeds[] = {
    {"加油站", "加个?点?油"}, {"停车场", "停个?一?下?车|泊车"}, {"充电站", "充个?点?电|给车充电"}, {"厕所", "上个?下?(?:厕所|洗手间|卫生间)"},
    {"餐厅", "吃个?顿?(?:饭|午饭|晚饭|早饭|早餐|午餐|晚餐)|吃点?东西|吃点什么"}, {"取款机", "取个?点?(?:钱|现金)"}, {"药店", "买个?点?药"},
    {"医院", "看病|看个?医生|看急诊"}, {"洗车店", "洗个?一?下?车"}, {"汽修店", "修个?一?下?车|补个?胎"}, {"酒店", "住宿|住店|住酒店|住宾馆"},
    {"理发店", "理个?发|剪个?头发?"}, {"咖啡店", "喝个?点?杯?咖啡"},
};
QVector<Rule> needs() {
    QVector<Rule> list;
    for (const auto& n : kNeeds) {
        const QString doing = QString::fromUtf8(n.doing);
        const auto add = [&](Kind kind, const QString& pattern) {
            list.append(matches(kind, pattern.arg(doing).toUtf8().constData()));
            list.last().fixed = QString::fromUtf8(n.category);
        };
        add(Kind::FindNearby, QStringLiteral("^(?:我|车子?|(?:这?附近|就近)|<哪里>|可以|能|想要|想|要|该|得|找|搜|一?个|地方|有没有|有)*(?:%1)(?:的地方|的地儿|一下)?$|^我?(?:车子?)?(?:要|该|得|快)+(?:%1)了$"));
        add(Kind::NavigateToNearby, QStringLiteral("^<去>(?:找|一?个|地方)*(?:%1)(?:的地方|的地儿|一下)?$"));
    }
    return list;
}

// 顺序从具体到一般，先匹配的生效：“关闭语音播报”不能被当成“停止导航”，“继续导航”不能被当成“开始导航”。
// “暂停”“放大”这样的短词要占满整句才算，句子里碰巧出现的不算（“播放大眼睛”“雨还在继续下”）。
const QVector<Rule>& rules() {
    static const QVector<Rule> table = QVector<Rule>{
        matches(Kind::VoiceGuidanceOn, "^(?:取消|解除|关闭|关掉|退出)静音$|^(?:打开|开启|开|恢复|启用)<播报>(?:功能)?$|^把?<播报>(?:功能)?(?:给我)?(?:打开|开启|恢复|开一?下)$"),
        matches(Kind::VoiceGuidanceOff,
                "^(?!.*(?:电台|麦克风|电脑|手机)).{0,8}静音(?:一下|模式)?$|^(?:关闭|关掉|关了|停止|停掉|取消|不要|别)<播报>(?:功能)?了?$|^把?<播报>(?:功能)?(?:给我)?(?:关闭|关掉|关了|停掉|停了|取消|关一?下)$|"
                "^(?:别|不要|不用|停止)再?(?:说话?|播报?|出声|讲话?|吵|提示)了?$|^(?:保持)?安静一?[点下]?$|^闭嘴$"),
        contains(Kind::Reroute, "重新规划 重新计算 重新导航 重新算路 换条路 换一条路 换个路线 重算"),
        matches(Kind::Reroute, "^重新(?:帮我)?(?:算|选|找|规划)(?:一?下|一?条)*(?:路线?)?$|^换(?:一?条|个|一个)?(?:别的|其他的?|另外的?)?(?:路线?|线路)$|^(?:走|换)(?:另外?|别的|其他的?)一?条?(?:路线?)$|^有没有(?:别的|其他的?)(?:路线?)$|^绕路$"),
        matches(Kind::WhereAmI,
                "^(?:我们?|咱们?|车子?|现在|目前)(?:现在|目前|这)?(?:是)?(?:在|走到|开到|到)了?(?:哪里|哪儿|哪个?位置|哪条路|哪|什么地方|什么位置)了?$|^(?:走|开)到哪里?了$|"
                "^(?:<找>)?(?:这|这里|这儿|(?:我现在的|我的|当前|现在的)位置)<在哪>$|^(?:看看|看|查看|查|显示)?(?:一下)?(?:我|我们)?(?:现在|当前|目前)?的?位置$(?<!^位置)(?<!看位置)|^(?:看看|看|查)(?:一下)?我(?:现在)?在哪里?$"),
        matches(Kind::SetStartToMyLocation,
                "^(?:重新|再)?定位(?:一下|到)?(?:我|自己|起点)?(?:现在|当前|目前)?的?(?:位置|这里)?$|^回到?(?:我|当前|现在|目前|的)+位置$|^(?:以|用|拿)<这里>(?:为|当|当作|作为|做)<起点>$"),
        between("^<查>从(?!来没|来不|来都|小到大|小就|前有|此|头到)(.+?)(?:出发|开始|导航|开车|坐车|走路)*(?:到|去|前往)(.+?)(?:<怎么走>|的?路线|的?走法|(?:大概|大约)?(?:有|要|需要)?(?:开|走)?<多远>)?$", Rule::DoubtfulPlace),
        between("^(?!<去>|从|回|规划|查|看|搜|找)(.+?)(?:到|去)(.+?)(?:<怎么走>|的?路线|(?:大概|大约)?(?:有|要|需要)?(?:开|走)?<多远>)$", Rule::DoubtfulPlace),
        matches(Kind::SetStart,
                "^(?:把|将)?(?:我的)?<起点>(?:<设为>|是|为|在)(.+)$|^设(?:置|定)?<起点>(?:为|成|到|在)?(.+)$|^(?:把|将)?(.+?)(?:<设为>|作为|当作|当)<起点>$|^(?:设|以|用)(.+?)(?:为|当|作为)<起点>$|^<起点>(.+)$",
                Rule::Place, Kind::SetStartToMyLocation),
        matches(Kind::SetStart, "^从(.+?)(?:出发|开始走|开始|走)$", Rule::DoubtfulPlace, Kind::SetStartToMyLocation),
        matches(Kind::ClearRoute, "^(?:把|将)?<路线>(?:给我|给|都)?<清除>$|^<清除><路线>$|^(?:清除|清空)$|^不要(?:这条)?路线了$|^重置路线$"),
        matches(Kind::SetDestination,
                "^(?:把|将)?(?:我的)?<终点>(?:<设为>|是|为|在)(.+)$|^设(?:置|定)?<终点>(?:为|成|到|在)?(.+)$|^(?:把|将)?(.+?)(?:<设为>|作为|当作|当)<终点>$|^(?:设|以|用)(.+?)(?:为|当|作为)<终点>$|^改(?:道)?(?:去|到)(.+)$",
                Rule::Place),
        matches(Kind::SaveFavorite, "^(?:把|将)?<这里>?(?:收藏|保存|标记|标注|记住|记下|存)(?:一下|起来|下来)?<这里>?(?:一下|起来|下来)?(?:(?:为|成|叫做|叫|作为)(.+))?$(?<!^存)", Rule::Name, Kind::SaveFavorite),
        matches(Kind::SaveFavorite, "^(?:把|将)?<这里>(?:<设为>|标为|记为)(.+)$", Rule::Name),
        contains(Kind::RouteOverview, "路线总览 全程总览 查看路线 显示路线 看全程 全程概览 路线全览 全览 查看全程 路线预览"),
        matches(Kind::RouteOverview, "^(?:查看|显示|展示|看看|看)?(?:一下)?(?:(?:整个|整条|全部|完整|所有|当前)的?)*(?:路线|线路|全程)的?(?:全程|总览|概览|预览|全貌|全图|路线|图)?$"),
        matches(Kind::GeneralMode, "^(?:关闭|关掉|退出|取消|不要)<驾车>模式$|(?:一般|普通|步行)模式|所有道路|^<换成>(?:一般|普通|步行)$"),
        matches(Kind::DrivingMode, "<驾车>模式|^<换成><驾车>$|^我是?开车的?$"),
        matches(Kind::LightTheme, "^(?:关闭|关掉|退出|取消|不要)<深色>(?:模式|主题)$|<浅色>(?:模式|主题)(?<!(?:关闭|关掉|退出|取消)..(?:模式|主题))|^<换成>?<浅色>(?<!晚上|白天)$"),
        matches(Kind::DarkTheme, "^(?:关闭|关掉|退出|取消)<浅色>(?:模式|主题)$|<深色>(?:模式|主题)|^<换成>?<深色>(?<!晚上|夜间|夜晚)$"),
    } + needs() + QVector<Rule>{
        nearby("加油站", "^我?(?:车子?)?(?:快要|快|要)?没油了$"),
        nearby("餐厅", "^(?:<找>)?(?:<附近>)?的?(?:<哪里>)?(?:有没有|有什么|有啥|有哪些|有)?(?:一?些|点)?(?:好吃的|吃的|美食)(?:店|地方)?(?:没有?|推荐)?$"),
        nearby("餐厅", "^(?:我|肚子)*(?:有点|好|都|快)?饿了?$"),
        matches(Kind::FindNearby, "^我?(?:想要|想|要)吃(?:个|点|些|一?[碗份顿])?(.+)$", Rule::DoubtfulPlace),
        matches(Kind::FindNearby, "^(?:我|我们)?(?:在)?<附近>(?:都)?(?:<哪里>)?(?:有没有|有什么|有哪些|有)(.+?)(?:没有?)?$|^<哪里>(?:有没有|有|能找到|可以找到)(.+)$", Rule::DoubtfulPlace),
        matches(Kind::FindNearby, "^(?:<找>)?(?:<附近>)?(?:有没有|有)(<类别>)(?:没有?)?$", Rule::Place),
        // “找/去 + 最近/附近 + 地点”；以导航动词开头时同时开始导航。
        matches(Kind::NavigateToNearby,
                "^<去>(?:<找>)?(?:离我|离这里?|离这儿|离当前位置|距离我)?(?:最近|附近|就近|周边|周围)(?:的地方)?的?(?:一个|一家|一处)?(.+?)(?:<在哪>)?$|"
                "^<去>(?:<找>)?(?:一个|一家|一处|个)(.+)$|^带我找(?:一个|一家|个)?(.+)$|^<去>(?:找|搜)(<类别>)$",
                Rule::Place),
        matches(Kind::FindNearby,
                "^(?:<找>)?(?:(?:离我|离这里?|离这儿|离当前位置|距离我|距离这里?)?最近的|(?:离我|离这里?|离这儿|距离我)最近|(?:附近|就近|周边|周围|旁边|身边)的?)(?:找|搜)?(?:一个|一家|一处|个)?(.+?)(?:<在哪>|<怎么走>|有?<多远>)?$|"
                "^(?:<找>)?最近(<类别>)(?:<在哪>|<怎么走>)?$|^<找>最近(.+)$",
                Rule::DoubtfulPlace),
        // “去…怎么走”“…有多远”：只规划路线，不开始导航。
        matches(Kind::SetDestination, "^<查>(?:去|到|前往)(.+?)[的走]?(?:最(?:[快短近好]|通畅|顺畅|方便)的?)?(?:路线|走法|的路程|的距离)$|^<查>(?:去|到|前往)(.+?)的路$|^<查>(?:去|到|前往)?(?!还)(.+?)(?:<怎么走>)$|^(?:怎么|如何|咋)(?:去|到|走到|开到)(.+)$", Rule::DoubtfulPlace),
        matches(Kind::AskRemaining,
                "^(?:(?:离|距离|到|去).{1,12}?)?(?:我们|我|现在|大概|大约|路上|这里|这儿|前面|导航)*(?:还|剩)(?:有|要|剩下?|得|需要?|差|下)*(?:大概|大约)?(?:要|开|走|坐)*<多远>(?:才|就)?(?:能|可以)?(?:(?:到达?|抵达)<终点>?|走完)?$|"
                "^(?:我们|我|现在|大概|大约|预计|估计)*(?:要|得)?(?:什么时候|几点钟?|多久|多长时间)(?:才|就)?(?:能|可以|会)?(?:到达?|抵达)<终点>?$|^(?:要|需要)?(?:大概|大约)?(?:要|再)?(?:开|走)<多远>(?:才|就)?(?:能|可以)?(?:到达?|抵达)<终点>?$|"
                "^(?:预计|大概)?(?:到达|抵达)(?:<终点>)?的?(?:剩余)?时间$|^(?:<查>)?(?:离|距离|到)?<终点>的?(?:还)?(?:预计|剩余|大概)(?:的?(?:用时|时间|距离|里程|路程))$|^剩余(?:的?(?:时间|距离|路程|里程))?(?:多少|<多远>)?$|^(?:我们)?(?:快|要)?到(?:目的地|终点)?了(?:吗|没有?)$|^(?:离|距离|到)?<终点>(?:还)?(?:有|要)?<多远>$|^(?:有|要)?多[远久]$"),
        matches(Kind::SetDestination, "^(?:去|到|离|距离)(?!.*还)(.+?)(?:大概|大约)?(?:离这里?|离我|离这儿)?(?:有|要|需要|得)?(?:开|走)?<多远>$|^(?!.*还)(.+?)(?:离这里?|离我|离这儿|大概|大约)*(?:有|要|需要|离这里?|离我)<多远>$", Rule::DoubtfulPlace),
        matches(Kind::ResumeNavigation, "^(?:导航)?(?:继续|接着|恢复)(?:导航|走|开|出发|行驶|前进)?(?:一下)?$|继续导航|恢复导航|^(?:取消|解除|结束)暂停$"),
        matches(Kind::PauseNavigation, "^(?:把)?(?:导航)?(?:先)?暂停(?:一?下|一会儿?)?(?:导航)?(?:一?下|一会儿?)?$|暂停导航|^(?:导航)?先?停一?[下会停]儿?$"),
        matches(Kind::StopNavigation,
                "(?:停止|结束|退出|取消|关闭|关掉|终止|中止)导航(?!声|语音|播报|提示|收藏|模式|软件)|^(?:停止|结束|退出|终止)$|^(?:把)?(?:这次|本次)?导航(?:给我|给)?(?:停止|结束|关闭|关掉|关了|停掉|停了|取消|终止|停)$|^(?:停止|结束|退出|取消|关闭)(?:这次|本次|当前)的?导航$|"
                "^先?(?:不想|不用|不要|不需要|别|不)再?导航了?$|^我?先?(?:不想|不用|不要|别|不)去了$"),
        matches(Kind::NavigateTo, "^(?:开始|打开|启动|开启|开个?)?导航(?:到|去|至|前往|回)(.+)$|^(?:带|送|领|载)我们?(?:去趟|去|到|回)(?!吃|喝|玩)(.+)$", Rule::Place),
        matches(Kind::StartNavigation, "(?:开始|启动)导航(?!软件|声|语音|模式|播报|收藏)|^(?:打开|开启|进入)导航$|^导航(?:开始)?$|^(?:开始|出发|走|开始走|开始出发|启程)$|^可?以?(?:出发|开始|走)了$(?<!^走了)(?<!^开始了)"),
        matches(Kind::ZoomIn, "^(?:把|将)?(?:地图|画面|视图|屏幕)?再?(?:放大|拉近)<一点>*(?:地图|画面)?<一点>*$|^(?:把|将)?(?:地图|画面|视图)(?:显示|调|放)?再?大<一点>$"),
        matches(Kind::ZoomOut, "^(?:把|将)?(?:地图|画面|视图|屏幕)?再?(?:缩小|拉远)<一点>*(?:地图|画面)?<一点>*$|^(?:把|将)?(?:地图|画面|视图)(?:显示|调|缩)?再?小<一点>$"),
        matches(Kind::NavigateTo, "^(?:导航|带我|送我|开车|出发|开|走|打车)*回(家|公司|单位|学校|宿舍|酒店|宾馆|老家)(?:去)?了?$"),
        matches(Kind::NavigateTo,
                "^导航(?!一下|软件|声|语音|模式|播报|收藏|地图|系统|设置|功能|开始|结束|停止|暂停|继续|音量|打开|关[闭掉了]|取消|视角|怎|不|没|了|错|的|是|在|太[大小吵慢快]|仪(?!表))(.+)$|^到(.+)去$|^往(?![回前后上下左右])(.+)(?:走|开)$|^导(?:航)?一下(.+)$|"
                "^(?:开始|出发|开车|开|走|打车)?(?:去趟|去|到|前往|往(?![回前后上下左右]))(.+)$",
                Rule::DoubtfulPlace),
        matches(Kind::FindNearby, "^(.+?)的?(?:位置)?<在哪>$|^(.+?)的位置$|^(?:搜索|搜搜|搜|寻找|找到|找找|找|查找)(?:一下|下)?(?!了|到|回|不|索$)(?:一个|一家|个)?(.{2,})$|^<找>(<类别>)$", Rule::DoubtfulPlace),
        matches(Kind::SetDestination, "^<终点>(?!保存|收藏|信息|有|和|附近|周边|周围|旁边)(.+)$", Rule::DoubtfulPlace),
    };
    return table;
}

QString normalizeHeard(const QString& text) {
    QString s = text;
    for (int i = 0; i + 1 < kTraditional.size(); i += 2) s.replace(kTraditional[i], kTraditional[i + 1]);
    static const QRegularExpression ignored(kIgnored);
    return s.remove(ignored);
}
}  // namespace
QString withoutFillers(const QString& text) {
    static const QRegularExpression start(kRemoveStart), end(kRemoveEnd);
    return normalizeHeard(text).remove(start).remove(end);
}
namespace {
QString placeName(QString text) {
    static const QRegularExpression start(kPlaceStart), end(kPlaceEnd);
    return text.remove(start).remove(end);
}
bool looksLikePlace(const QString& text) {
    static const QRegularExpression other(kNotPlace);
    return !other.match(text).hasMatch();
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
    const QString s = withoutFillers(text);
    if (s.isEmpty() || isNegated(text)) return c;
    for (const auto& rule : rules()) {
        const auto m = rule.pattern.isEmpty() ? QRegularExpressionMatch() : rule.expression.match(s);
        if (!m.hasMatch() && !containsAny(s, rule.anyOf)) continue;
        QString argument = rule.fixed, destination;
        const bool place = rule.argument == Rule::Place || rule.argument == Rule::DoubtfulPlace;
        if (rule.hasDestination) destination = placeName(m.captured(2));
        for (int i = 1; i <= m.lastCapturedIndex() && argument.isEmpty(); ++i) argument = m.captured(i);
        if (place) argument = placeName(argument);
        const bool here = rule.whenHere != Kind::None && isHere(argument);
        if (rule.argument == Rule::DoubtfulPlace && !here && !(looksLikePlace(argument) && looksLikePlace(destination))) continue;
        c.kind = here ? rule.whenHere : rule.kind;
        if (!here) c.argument = argument;
        c.destination = destination;
        return c;
    }
    return c;
}

bool isNegated(const QString& text) {
    static const QRegularExpression negated(kNegated);
    return negated.match(withoutFillers(text)).hasMatch();
}

QStringList voicePhrases() { return kPhrases; }

VoiceAnswer parseVoiceAnswer(const QString& text) {
    const QString s = normalizeHeard(text), core = withoutFillers(text);
    if (kYes.contains(core) || kNo.contains(core)) return kYes.contains(core) ? VoiceAnswer::Yes : VoiceAnswer::No;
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
        if (!r.pattern.isEmpty()) o["pattern"] = r.pattern;
        if (r.argument == Rule::Place || r.argument == Rule::DoubtfulPlace) o["isPlace"] = true;
        if (r.argument == Rule::DoubtfulPlace) o["checkPlace"] = true;
        if (r.hasDestination) o["hasDestination"] = true;
        if (!r.fixed.isEmpty()) o["argument"] = r.fixed;
        if (r.whenHere != Kind::None) o["intentWhenHere"] = voiceIntentId(r.whenHere);
        list.append(o);
    }
    return QJsonDocument(QJsonObject{
        {"version", 3},
        {"normalize", QJsonObject{{"traditionalToSimplified", kTraditional}, {"remove", kIgnored}, {"removeStart", kRemoveStart}, {"removeEnd", kRemoveEnd}}},
        {"place", QJsonObject{{"removeStart", kPlaceStart}, {"removeEnd", kPlaceEnd}, {"refuse", kNotPlace}}},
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
