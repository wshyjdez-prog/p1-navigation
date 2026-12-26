#pragma once
// 把一条指令变成“要说什么、要做什么、要不要先确认”。只根据传入的状态判断，不执行任何操作。
// 桌面程序离线时（LocalMapSource）和服务端（POST /voice/commands）调用同一个函数，
// 所以同样的话、同样的状态和数据，在线与离线得到同样的回答。
#include "app/voice/VoiceCommands.h"
#include "app/voice/VoicePlaces.h"
#include "protocol/VoiceProtocol.h"

#include <QPointF>
#include <QString>

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace p1::app {

// 说话时的状态。
struct VoiceSituation {
    bool mapOpen = true;
    bool navigating = false, paused = false;
    QString navigationHandle;           // 在线导航的会话编号；本机导航为空
    bool driving = false;               // 路线模式
    // 当前位置（导航中为车辆，否则为最近一次定位）、起点、终点、地图视野中心。
    std::optional<QPointF> position, start, destination, viewCenter;
};

// 地点查找，在调用线程执行；失败抛出 std::exception。
struct VoicePlaceLookup {
    QString unavailable;                // 非空：当前地图不能查找地点的原因
    std::function<std::optional<PlaceHit>(const QString& spoken, QPointF origin)> nearest;
    // 读音最接近的地点；similarity 用来比较几个候选。
    std::function<std::optional<PlaceHit>(const QString& spoken, QPointF origin, double* similarity)> similar;
    std::function<std::optional<PlaceHit>(QPointF origin)> around;  // 附近有名称的地点
};
// 在一份导入数据里查找。
VoicePlaceLookup placesIn(const QString& cachePath, const std::shared_ptr<std::atomic_bool>& cancelled);

// “这里”“我的位置”等说法，指当前位置。
bool meansHere(const QString& place);
// 可以按收藏名回答的指令（“导航到公司”“从家出发”）。“最近的…”不查收藏。
bool mayNameFavorite(VoiceCommandKind kind);

// 从识别的各个候选（按可信程度排列）中选出指令：第一个听得懂的；都听不懂时取读音最接近的固定短句。
// heard 为所选候选的原文，candidates 为全部候选。只看文字，不查地图；客户端用它决定要不要在本机执行。
VoiceCommand chooseVoiceCommand(const QStringList& heard);

// 查过地图后再从各个候选中选：名称对得上的优先，其次是读音最接近的。
// 选中的不是第一个候选说到的名称时，回答会先问“你是说……吗？”。
protocol::VoiceReply interpretHeard(const QStringList& heard, const VoiceSituation& situation, const VoicePlaceLookup& places);
// 已经选定指令、不需要查地图时用（没有打开地图，或说的是收藏）。favorite：客户端在本机收藏中找到的同名地点，
// RouteBetween 时是终点；收藏不上传，服务端总是为空。
protocol::VoiceReply interpretVoiceCommand(const VoiceCommand& command, const VoiceSituation& situation,
                                           const std::optional<protocol::VoiceCandidate>& favorite = {});

}  // namespace p1::app
