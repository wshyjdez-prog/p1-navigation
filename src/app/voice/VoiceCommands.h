#pragma once
// 1 号：文字指令解析与播报文字。只依赖 Qt Core 和公共契约，不依赖语音引擎，
// 供桌面应用（VoiceNavigationBridge）和服务端共用同一份实现。
#include "contracts/NavigationTypes.h"

#include <QByteArray>
#include <QMetaType>
#include <QString>
#include <QStringList>

namespace p1::app {

enum class VoiceCommandKind {
    None,
    StartNavigation,
    StopNavigation,
    PauseNavigation,
    ResumeNavigation,
    Reroute,
    AskRemaining,
    ZoomIn,
    ZoomOut,
    NavigateTo,
    VoiceGuidanceOn,
    VoiceGuidanceOff,
    // 第 4 次作业新增（地点与地图操作，由应用层执行）：
    FindNearby,            // “定位最近的停车场”：最近的该类地点设为终点
    NavigateToNearby,      // “导航到最近的加油站”：设为终点并开始导航
    SetStart,              // “起点设为黄鹤楼”“从公司出发”
    SetDestination,        // “终点设为武汉大学”
    SetStartToMyLocation,  // “定位我的位置”“从这里出发”：定位并设为起点
    WhereAmI,              // “我在哪”
    SaveFavorite,          // “把这里收藏为家”
    ClearRoute,            // “清除路线”
    RouteOverview,         // “路线总览”
    DrivingMode,           // “行车模式”
    GeneralMode,           // “一般模式”
    DarkTheme,             // “夜间模式”
    LightTheme,            // “白天模式”
    RouteBetween           // “从武汉大学到黄鹤楼”：设置起终点并规划
};

struct VoiceCommand {
    VoiceCommandKind kind = VoiceCommandKind::None;
    QString argument;  // NavigateTo/SetStart/SetDestination 的地点、FindNearby 的类别或名称、SaveFavorite 的收藏名
    QString heard;     // 原始识别文本
    QString destination = {};      // 只用于 RouteBetween，此时 argument 是起点
    QStringList candidates = {};   // 识别给出的全部候选，见 chooseVoiceCommand()
};

// 识别文本 → 指令。容忍 ASR 的分词空格、标点、繁体输出，以及 withoutFillers() 去掉的口头语。
// 按 VoiceCommands.cpp 中的规则表从上到下匹配，先命中的生效。
VoiceCommand parseVoiceCommand(const QString& text);
// 去掉标点、句首的客套话（“你能不能帮我”）和句尾的语气词，剩下说的事。
QString withoutFillers(const QString& text);
// “不要停止导航”这类说法：不执行任何指令，也不看其他候选。
bool isNegated(const QString& text);
// 可能说到的短句，{} 换成地名；用作识别的词表，也用来按读音纠正。
QStringList voicePhrases();
QString voiceCommandName(VoiceCommandKind kind);
// 接口中的意图名称，例如 "navigateToNearby"；None 为空。
QString voiceIntentId(VoiceCommandKind kind);
// 断网也能用的固定指令：客户端识别后直接在本机执行，不发给服务端。
bool runsOnClient(VoiceCommandKind kind);
// 对“要……吗？”的回答；整句就是“确认”“取消”这类词时才算。
enum class VoiceAnswer { None, Yes, No };
VoiceAnswer parseVoiceAnswer(const QString& text);
// 上面全部规则的 JSON，供安卓客户端使用；与 resources/voice/command-rules.json 相同（测试检查）。
QByteArray voiceRulesJson();
// 引导指令 → 播报文本（text 为空时按动作类型与距离生成）。
QString guidanceSpeech(const p1::contracts::GuidanceInstruction& instruction);
QString distanceSpeech(double metres);

}  // namespace p1::app

Q_DECLARE_METATYPE(p1::app::VoiceCommand)
