#pragma once
// 服务端接口 /api/v1 的字段、错误码与 C++ 类型互相转换；服务端和客户端共用这一份。
// 字段含义以 docs/server-api.md 为准。只依赖 Qt Core。
#include "contracts/StorageTypes.h"
#include "protocol/MapProtocol.h"
#include "protocol/NavigationProtocol.h"
#include "protocol/VoiceProtocol.h"

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QVector>

namespace p1::protocol {

inline constexpr char kServiceName[] = "p1-map-server";
inline constexpr char kApiVersion[] = "1";
inline constexpr char kApiPrefix[] = "/api/v1";
inline constexpr int kDefaultPort = 8090;
inline constexpr int kMinTokenLength = 32;
// 离线包里地图文件的固定位置；接口每个数据集只提供这一个文件。
inline constexpr char kDatasetFilePath[] = "data/map.sqlite";
inline constexpr char kDatasetFormat[] = "osm-sqlite";
// 差量在 OfflineFileDelta::path 中的写法（客户端），对应 /datasets/{id}/deltas/{旧文件的 SHA-256}。
QString datasetDeltaPath(const QString& baseSha256);

enum class ErrorCode {
    InvalidRequest,
    Unauthorized,
    NotFound,
    DatasetNotFound,
    InvalidTile,
    TileNotFound,
    NoRoadNearby,
    NoRoute,
    PointsTooClose,
    AreaTooLarge,
    RouteExpired,
    SessionNotFound,
    SessionEnded,
    SessionLimit,
    ActionNotAllowed,
    MapPreparing,
    Timeout,
    MethodNotAllowed,
    DatasetChanged,
    LengthRequired,
    BodyTooLarge,
    HeadersTooLarge,
    RangeNotSatisfiable,
    RateLimited,
    ServerBusy,
    Internal,
};

const char* toString(ErrorCode code);  // 例如 "DATASET_NOT_FOUND"
int httpStatus(ErrorCode code);
bool retryable(ErrorCode code);

// 错误响应正文；message 可直接显示给用户，不得包含内部路径、位置或语音文字。
QByteArray errorBody(ErrorCode code, const QString& message, const QString& requestId);
// 从错误响应正文取出 code 与 message；不是本接口的格式时返回 false。
bool parseError(const QByteArray& body, QString* code, QString* message);

QJsonObject datasetToJson(const contracts::OfflinePackageInfo& info);
// 严格检查必需字段；忽略不认识的字段。
bool datasetFromJson(const QJsonObject& json, contracts::OfflinePackageInfo* info, QString* problem);

// 列表中的一项：可下载的文件，以及（服务端支持时）在线底图的参数。
struct DatasetOffer {
    contracts::OfflinePackageInfo package;
    std::optional<TileInfo> tiles;
    std::optional<VectorTileInfo> vectorTiles;  // 没有时不能显示 3D 建筑
    // 可以在线规划的路线模式。旧服务端（1.0.0）没有这一项，只支持这两种。
    QStringList routeModes{QStringLiteral("general"), QStringLiteral("driving")};
};
QByteArray datasetsBody(const QVector<DatasetOffer>& datasets);
// 单个数据集不合法时跳过并写入 problems；整个正文不合法时返回 false。
bool parseDatasets(const QByteArray& body, QVector<DatasetOffer>* datasets,
                   QStringList* problems, QString* problem);

}  // namespace p1::protocol
