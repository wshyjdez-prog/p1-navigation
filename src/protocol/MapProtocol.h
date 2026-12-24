#pragma once
// 在线底图、地点搜索与路径规划接口的字段（docs/server-api.md 第 4–6 节）。
// 坐标在 C++ 中用 QPointF（x=经度，y=纬度），在 JSON 中写明 latitude/longitude。
#include <QByteArray>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

class QJsonObject;

namespace p1::protocol {

struct TileInfo {
    int minZoom = 0, maxZoom = 18;
    QVector<int> sizes;
    QStringList themes;
    QString revision;  // 内容或样式变化时改变；作为 v 参数
};
QJsonObject tileInfoToJson(const TileInfo& info);
std::optional<TileInfo> tileInfoFromJson(const QJsonObject& json);

struct PoiQuery {
    QString text, category;
    std::optional<QPointF> origin;
    int limit = 20;
};
struct Poi {
    QString id, name, category, kind, kindLabel;
    QPointF at;
    std::optional<double> distanceMeters;
};
QByteArray poiQueryBody(const PoiQuery& query);
bool parsePoiQuery(const QByteArray& body, PoiQuery* query, QString* problem);
QByteArray poisBody(const QVector<Poi>& pois, bool truncated);
bool parsePois(const QByteArray& body, QVector<Poi>* pois, bool* truncated, QString* problem);

struct RouteQuery {
    QString datasetId;
    QPointF origin, destination;
    bool driving = false;
};
struct RouteManeuver {
    QString type, instruction, roadName;
    double distanceFromStartMeters = 0;
    int polylineIndex = 0;
    QPointF at;
};
struct RouteSpeedLimit { double fromMeters = 0, toMeters = 0; int limitKmh = 0; QString roadName; };
struct RouteWarning { QString code, message; };
struct RouteResult {
    QString datasetId, algorithm;
    int datasetVersionCode = 0;
    bool driving = false;
    double distanceMeters = 0;
    QVector<QPointF> polyline;
    QVector<RouteManeuver> maneuvers;
    QVector<RouteSpeedLimit> speedLimits;
    QVector<RouteWarning> warnings;
    QString routeId;         // 用于开始导航；只在 /routes 的响应里有
    qint64 expiresAtMs = 0;  // routeId 的有效期
};
QByteArray routeQueryBody(const RouteQuery& query);
bool parseRouteQuery(const QByteArray& body, RouteQuery* query, QString* problem);
QByteArray routeBody(const RouteResult& route);
bool parseRoute(const QByteArray& body, RouteResult* route, QString* problem);
QJsonObject routeToJson(const RouteResult& route);
bool routeFromJson(const QJsonObject& json, RouteResult* route, QString* problem);

}  // namespace p1::protocol
