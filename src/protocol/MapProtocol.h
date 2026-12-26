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

// 矢量瓦片（.mvt）：带高度的建筑和单独的地名，供 3D 视图使用。
struct VectorTileInfo {
    int minZoom = 0, maxZoom = 16;  // 建筑只在 maxZoom 这一级
    QString revision;               // 作为 v 参数，与 TileInfo::revision 分开
    QString attribution;            // 显示 3D 建筑时另外注明的来源；可为空
};
QJsonObject vectorTileInfoToJson(const VectorTileInfo& info);
std::optional<VectorTileInfo> vectorTileInfoFromJson(const QJsonObject& json);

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

// 附近的地点名称，客户端用作语音识别的词表。
inline constexpr int kMaxPlaceNames = 3000;
QByteArray placeNamesQueryBody(QPointF origin, int limit);
bool parsePlaceNamesQuery(const QByteArray& body, QPointF* origin, int* limit, QString* problem);
QByteArray placeNamesBody(const QStringList& names);
bool parsePlaceNames(const QByteArray& body, QStringList* names, QString* problem);

// 路线模式："general"、"driving"（路程最短）、"fastest"（时间最短）、"fewerSignals"（少红绿灯）。
// 服务端是否支持见 DatasetOffer::routeModes。
bool isRouteMode(const QString& mode);
struct RouteQuery {
    QString datasetId;
    QPointF origin, destination;
    QString mode = QStringLiteral("general");
};
struct RouteManeuver {
    QString type, instruction, roadName;
    double distanceFromStartMeters = 0;
    int polylineIndex = 0;
    QPointF at;
};
struct RouteSpeedLimit { double fromMeters = 0, toMeters = 0; int limitKmh = 0; QString roadName; };
// 路线经过的一段道路。
struct RouteRoad {
    double fromMeters = 0, toMeters = 0;
    QString name;           // 未标注为空
    int lanes = 0;          // 整条道路的车道数，0 = 未标注
    QStringList turnLanes;  // 行驶方向上从左到右每条车道的标线，如 "left"、"through;right"；没有数据为空
};
struct RouteWarning { QString code, message; };
struct RouteResult {
    QString datasetId, algorithm;
    int datasetVersionCode = 0;
    QString mode;
    double distanceMeters = 0;
    std::optional<double> estimatedSeconds;  // 按限速估算，不含停车等待；一般模式没有
    std::optional<int> signalJunctions;      // 经过的信号路口数；一般模式或数据里没有红绿灯时没有
    QVector<QPointF> polyline;
    QVector<RouteManeuver> maneuvers;
    QVector<RouteSpeedLimit> speedLimits;
    QVector<RouteRoad> roads;  // 1.0.0 的服务端没有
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
