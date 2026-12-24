#pragma once
// 在线导航会话接口的字段（docs/server-api.md 第 7 节）。坐标约定同 MapProtocol.h。
#include "contracts/NavigationTypes.h"
#include "protocol/MapProtocol.h"

#include <QByteArray>
#include <QPointF>
#include <QString>
#include <QVector>

#include <optional>

namespace p1::protocol {

inline constexpr int kMaxLocationSamples = 20;   // 每次上传的定位点
inline constexpr int kMaxEventWaitMs = 25000;
inline constexpr int kMaxSnapshotWaitMs = 5000;

// "turnLeft" 等；直行到终点为 "straight"，没有对应写法的为 "other"。
QString maneuverType(contracts::GuidanceKind kind);
contracts::GuidanceKind maneuverKind(const QString& type);

struct NavigationStart {
    QString clientRequestId;          // 重试时相同；可为空
    QString routeId;                  // 与 route 二选一
    std::optional<RouteQuery> route;
};
QByteArray navigationStartBody(const NavigationStart& start);
bool parseNavigationStart(const QByteArray& body, NavigationStart* start, QString* problem);

struct LocationSample {
    qint64 sequence = 0, timestampMs = 0;
    QPointF at;
    std::optional<double> accuracyMeters, speedMps, bearingDegrees;
};
struct LocationUpload {
    bool simulated = false;
    QVector<LocationSample> samples;
};
struct LocationReceipt { qint64 acceptedSequence = 0, lastEventSequence = 0; };
QByteArray locationUploadBody(const LocationUpload& upload);
bool parseLocationUpload(const QByteArray& body, LocationUpload* upload, QString* problem);
QByteArray locationReceiptBody(const LocationReceipt& receipt);
bool parseLocationReceipt(const QByteArray& body, LocationReceipt* receipt, QString* problem);

struct NavigationPosition {
    QPointF at;
    std::optional<double> bearingDegrees, speedMps, accuracyMeters;
    qint64 sequence = 0;              // 对应上传的定位点
};
struct NextManeuver {
    int index = 0;
    QString type, instruction, roadName;
    QString displayText;              // 含距离，与 Linux 端转向卡文字相同
    double distanceMeters = 0;
};
struct NavigationState {
    QString sessionId;
    QString status;                   // navigating / offRoute / arrived / stopped
    QString message;                  // 暂时无法匹配等情况的说明，可直接显示
    qint64 serverTimeMs = 0, lastEventSequence = 0;
    qint64 processedSequence = 0;     // 最近处理完的定位点；不一定匹配成功
    int routeRevision = 1;
    bool paused = false, preparing = false, locationLost = false, rerouting = false, wrongWay = false, simulated = false;
    bool offRouteNow = false;         // 最近一次匹配偏离路线，还没有确认偏航
    std::optional<NavigationPosition> position;
    std::optional<double> distanceToRouteMeters, remainingDistanceMeters, estimatedRemainingSeconds;
    std::optional<NextManeuver> nextManeuver;
    std::optional<RouteResult> route;
};
QByteArray navigationStateBody(const NavigationState& state);
bool parseNavigationState(const QByteArray& body, NavigationState* state, QString* problem);
// 创建会话的响应：{ "sessionId", "snapshot" }。
QByteArray navigationCreatedBody(const NavigationState& state);
bool parseNavigationCreated(const QByteArray& body, NavigationState* state, QString* problem);

struct NavigationNotice {             // 一条事件
    qint64 sequence = 0, timestampMs = 0;
    QString type;                     // 见接口文档 7.4 节
    QString text;                     // announcement
    bool urgent = false;
    int validForMs = 0;
    int routeRevision = 0;            // routeUpdated
    QString message;                  // rerouteFailed
    QString reason;                   // stopped
};
struct NavigationNotices {
    qint64 serverTimeMs = 0, lastSequence = 0;
    bool missed = false;
    QVector<NavigationNotice> events;
};
QByteArray navigationNoticesBody(const NavigationNotices& notices);
bool parseNavigationNotices(const QByteArray& body, NavigationNotices* notices, QString* problem);

struct NavigationAction {
    QString clientActionId;           // 重试时相同；可为空
    QString action;                   // pause / resume / reroute / stop
    std::optional<QPointF> destination;
};
struct NavigationActionResult { QString status; bool paused = false; qint64 lastEventSequence = 0; };
QByteArray navigationActionBody(const NavigationAction& action);
bool parseNavigationAction(const QByteArray& body, NavigationAction* action, QString* problem);
QByteArray navigationActionResultBody(const NavigationActionResult& result);
bool parseNavigationActionResult(const QByteArray& body, NavigationActionResult* result, QString* problem);

}  // namespace p1::protocol
