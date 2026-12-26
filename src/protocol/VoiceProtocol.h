#pragma once
// 文字指令接口的字段（docs/server-api.md 第 8 节）。桌面程序离线理解指令时也用同一个 VoiceReply，
// 所以在线、离线的执行代码只有一份。坐标约定同 MapProtocol.h。
#include <QByteArray>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace p1::protocol {

inline constexpr int kMaxVoiceTextLength = 200, kMaxVoiceAlternatives = 10;

struct VoiceQuery {
    QString text, datasetId;
    QString sessionId;          // 正在在线导航时填写；空：没有导航
    bool driving = false;
    std::optional<QPointF> position, start, destination, viewCenter;
    QStringList alternatives = {};  // 识别给出的其他候选，按可信程度排列
};

struct VoiceCandidate {
    QString name, kindLabel;
    QPointF at;
    std::optional<double> distanceMeters;
};
struct VoiceSpeech { QString text; bool urgent = false; };

enum class VoiceActionType {
    SetStart, SetDestination,   // candidateIndex
    PlanRoute, StartNavigation,
    NavigationAction,           // text：pause / resume / stop / reroute
    ClearRoute, ShowRouteOverview,
    SetRouteMode,               // on：行车模式
    SetTheme,                   // on：深色
    SetVoiceGuidance,           // on：打开
    Zoom,                       // on：放大
    LocateMe,                   // on：定位后设为起点
    SaveFavorite,               // text：名称，可为空
    SpeakRemaining,
};
struct VoiceAction {
    VoiceActionType type;
    int candidateIndex = -1;
    QString text;
    bool on = false;
};

struct VoiceReply {
    bool understood = false;
    QString intent, intentName;     // 听不懂时 intent 为空
    QString argument;               // 地点或收藏名
    QVector<VoiceCandidate> candidates;
    // 为真时先问 confirmationPrompt，用户同意后才执行 actions，并播报 speechOnConfirm。
    bool needsConfirmation = false;
    QString confirmationPrompt;
    std::optional<VoiceSpeech> speech, speechOnConfirm;
    QVector<VoiceAction> actions;
};

QByteArray voiceQueryBody(const VoiceQuery& query);
bool parseVoiceQuery(const QByteArray& body, VoiceQuery* query, QString* problem);
QByteArray voiceReplyBody(const VoiceReply& reply);
// 有不认识的动作时返回 false：不能只执行一半。
bool parseVoiceReply(const QByteArray& body, VoiceReply* reply, QString* problem);

}  // namespace p1::protocol
