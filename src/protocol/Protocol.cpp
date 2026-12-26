#include "protocol/Protocol.h"
#include "protocol/MapProtocol.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

#include <cmath>
#include <optional>

namespace p1::protocol {
namespace {

struct ErrorRow { ErrorCode code; const char* name; int status; bool retryable; };
constexpr ErrorRow kErrors[] = {
    {ErrorCode::InvalidRequest, "INVALID_REQUEST", 400, false},
    {ErrorCode::Unauthorized, "UNAUTHORIZED", 401, false},
    {ErrorCode::NotFound, "NOT_FOUND", 404, false},
    {ErrorCode::DatasetNotFound, "DATASET_NOT_FOUND", 404, false},
    {ErrorCode::InvalidTile, "INVALID_TILE", 400, false},
    {ErrorCode::TileNotFound, "TILE_NOT_FOUND", 404, false},
    {ErrorCode::NoRoadNearby, "NO_ROAD_NEARBY", 422, false},
    {ErrorCode::NoRoute, "NO_ROUTE", 422, false},
    {ErrorCode::PointsTooClose, "POINTS_TOO_CLOSE", 422, false},
    {ErrorCode::AreaTooLarge, "AREA_TOO_LARGE", 422, false},
    {ErrorCode::RouteExpired, "ROUTE_EXPIRED", 404, false},
    {ErrorCode::SessionNotFound, "SESSION_NOT_FOUND", 404, false},
    {ErrorCode::SessionEnded, "SESSION_ENDED", 410, false},
    {ErrorCode::SessionLimit, "SESSION_LIMIT", 429, true},
    {ErrorCode::ActionNotAllowed, "ACTION_NOT_ALLOWED", 409, false},
    {ErrorCode::MapPreparing, "MAP_PREPARING", 503, true},
    {ErrorCode::Timeout, "TIMEOUT", 504, true},
    {ErrorCode::MethodNotAllowed, "METHOD_NOT_ALLOWED", 405, false},
    {ErrorCode::DatasetChanged, "DATASET_CHANGED", 409, false},
    {ErrorCode::LengthRequired, "LENGTH_REQUIRED", 411, false},
    {ErrorCode::BodyTooLarge, "BODY_TOO_LARGE", 413, false},
    {ErrorCode::RangeNotSatisfiable, "RANGE_NOT_SATISFIABLE", 416, false},
    {ErrorCode::RateLimited, "RATE_LIMITED", 429, true},
    {ErrorCode::HeadersTooLarge, "HEADERS_TOO_LARGE", 431, false},
    {ErrorCode::ServerBusy, "SERVER_BUSY", 503, true},
    {ErrorCode::Internal, "INTERNAL", 500, true},
};

const ErrorRow& row(ErrorCode code) {
    for (const auto& r : kErrors) if (r.code == code) return r;
    return kErrors[std::size(kErrors) - 1];
}

// JSON 数字 → 整数；拒绝小数、负数和超出双精度精确范围的值。
std::optional<qint64> count(const QJsonValue& value) {
    const double number = value.toDouble(-1);
    if (!value.isDouble() || number < 0 || number > 9007199254740991.0 || number != std::floor(number)) return std::nullopt;
    return qint64(number);
}

bool degrees(const QJsonObject& o, const char* key, double limit, double* out) {
    const QJsonValue value = o.value(QLatin1String(key));
    if (!value.isDouble() || !(std::abs(value.toDouble()) <= limit)) return false;
    *out = value.toDouble();
    return true;
}

}  // namespace

const char* toString(ErrorCode code) { return row(code).name; }
int httpStatus(ErrorCode code) { return row(code).status; }
bool retryable(ErrorCode code) { return row(code).retryable; }
QByteArray errorBody(ErrorCode code, const QString& message, const QString& requestId) {
    const QJsonObject error{{"code", QLatin1String(toString(code))},
                            {"message", message},
                            {"requestId", requestId},
                            {"retryable", retryable(code)}};
    return QJsonDocument(QJsonObject{{"error", error}}).toJson(QJsonDocument::Compact);
}

bool parseError(const QByteArray& body, QString* code, QString* message) {
    const QJsonObject error = QJsonDocument::fromJson(body).object().value(QLatin1String("error")).toObject();
    const QString name = error.value(QLatin1String("code")).toString();
    if (name.isEmpty()) return false;
    if (code) *code = name;
    if (message) *message = error.value(QLatin1String("message")).toString();
    return true;
}

QString datasetDeltaPath(const QString& baseSha256) { return QStringLiteral("deltas/") + baseSha256; }

QJsonObject datasetToJson(const contracts::OfflinePackageInfo& info) {
    const auto& file = info.files.first();
    QJsonObject o{{"id", info.id},
                  {"name", info.name},
                  {"version", info.version},
                  {"versionCode", info.versionCode},
                  {"sizeBytes", double(file.bytes)},
                  {"sha256", file.sha256},
                  {"format", info.format},
                  {"formatVersion", info.formatVersion},
                  {"features", QJsonArray::fromStringList(info.features)},
                  {"license", info.license},
                  {"attribution", info.attribution},
                  {"bounds", QJsonValue()},
                  {"center", QJsonValue()},
                  {"createdAtMs", QJsonValue()}};
    if (info.hasBounds)
        o["bounds"] = QJsonObject{{"minLatitude", info.minLat}, {"minLongitude", info.minLon},
                                  {"maxLatitude", info.maxLat}, {"maxLongitude", info.maxLon}};
    if (info.hasCenter) o["center"] = QJsonObject{{"latitude", info.centerLat}, {"longitude", info.centerLon}};
    QJsonArray deltas;
    for (const auto& delta : file.deltas)
        deltas.append(QJsonObject{{"fromSha256", delta.baseSha256}, {"sizeBytes", double(delta.bytes)}, {"sha256", delta.sha256}});
    if (!deltas.isEmpty()) o["deltas"] = deltas;
    const QDateTime created = QDateTime::fromString(info.createdAt, Qt::ISODateWithMs);
    if (created.isValid()) o["createdAtMs"] = double(created.toMSecsSinceEpoch());
    return o;
}

bool datasetFromJson(const QJsonObject& json, contracts::OfflinePackageInfo* info, QString* problem) {
    auto fail = [&](const char* field) {
        if (problem) *problem = QStringLiteral("字段 %1 缺失或不合法").arg(QLatin1String(field));
        return false;
    };
    static const QRegularExpression safeId(QStringLiteral("\\A[A-Za-z0-9_-]{1,64}\\z"));
    static const QRegularExpression safeSha(QStringLiteral("\\A[0-9a-f]{64}\\z"));
    contracts::OfflinePackageInfo r;
    r.id = json.value(QLatin1String("id")).toString();
    if (!safeId.match(r.id).hasMatch()) return fail("id");
    r.name = json.value(QLatin1String("name")).toString().left(200);
    if (r.name.isEmpty()) r.name = r.id;
    r.version = json.value(QLatin1String("version")).toString();
    if (r.version.isEmpty() || r.version.size() > 64) return fail("version");
    const auto versionCode = count(json.value(QLatin1String("versionCode")));
    if (!versionCode || *versionCode > std::numeric_limits<int>::max()) return fail("versionCode");
    r.versionCode = int(*versionCode);
    r.format = json.value(QLatin1String("format")).toString();
    if (r.format.isEmpty()) return fail("format");
    const auto formatVersion = count(json.value(QLatin1String("formatVersion")));
    if (!formatVersion || *formatVersion > std::numeric_limits<int>::max()) return fail("formatVersion");
    r.formatVersion = int(*formatVersion);
    for (const auto& feature : json.value(QLatin1String("features")).toArray())
        if (const QString name = feature.toString(); !name.isEmpty() && name.size() <= 64 && r.features.size() < 64) r.features.append(name);
    r.license = json.value(QLatin1String("license")).toString().left(200);
    r.attribution = json.value(QLatin1String("attribution")).toString().left(1024);

    contracts::OfflineFileInfo file;
    file.path = QLatin1String(kDatasetFilePath);
    file.role = QStringLiteral("map");
    file.mediaType = QStringLiteral("application/vnd.sqlite3");
    const auto bytes = count(json.value(QLatin1String("sizeBytes")));
    if (!bytes || *bytes == 0) return fail("sizeBytes");
    file.bytes = r.totalBytes = *bytes;
    file.sha256 = json.value(QLatin1String("sha256")).toString();
    if (!safeSha.match(file.sha256).hasMatch()) return fail("sha256");
    // 可选；不合法的差量忽略，仍可下载整份。
    for (const auto& value : json.value(QLatin1String("deltas")).toArray()) {
        const auto entry = value.toObject();
        const QString from = entry.value(QLatin1String("fromSha256")).toString(), sha = entry.value(QLatin1String("sha256")).toString();
        const auto size = count(entry.value(QLatin1String("sizeBytes")));
        if (size && *size > 0 && safeSha.match(from).hasMatch() && safeSha.match(sha).hasMatch())
            file.deltas.append({from, datasetDeltaPath(from), *size, sha});
    }
    r.files.append(file);

    if (const auto bounds = json.value(QLatin1String("bounds")); bounds.isObject()) {
        const auto b = bounds.toObject();
        if (!degrees(b, "minLatitude", 90, &r.minLat) || !degrees(b, "minLongitude", 180, &r.minLon) ||
            !degrees(b, "maxLatitude", 90, &r.maxLat) || !degrees(b, "maxLongitude", 180, &r.maxLon) ||
            r.minLat > r.maxLat || r.minLon > r.maxLon)
            return fail("bounds");
        r.hasBounds = true;
    }
    if (const auto center = json.value(QLatin1String("center")); center.isObject()) {
        if (!degrees(center.toObject(), "latitude", 90, &r.centerLat) || !degrees(center.toObject(), "longitude", 180, &r.centerLon))
            return fail("center");
        r.hasCenter = true;
    }
    if (const auto created = count(json.value(QLatin1String("createdAtMs"))))
        r.createdAt = QDateTime::fromMSecsSinceEpoch(*created, Qt::UTC).toString(Qt::ISODateWithMs);
    r.source = contracts::PackageSource::Remote;
    if (info) *info = r;
    return true;
}

QByteArray datasetsBody(const QVector<DatasetOffer>& datasets) {
    QJsonArray array;
    for (const auto& offer : datasets) {
        QJsonObject o = datasetToJson(offer.package);
        if (offer.tiles) o["tiles"] = tileInfoToJson(*offer.tiles);
        if (offer.vectorTiles) o["vectorTiles"] = vectorTileInfoToJson(*offer.vectorTiles);
        o["routeModes"] = QJsonArray::fromStringList(offer.routeModes);
        array.append(o);
    }
    return QJsonDocument(QJsonObject{{"datasets", array}}).toJson(QJsonDocument::Compact);
}

bool parseDatasets(const QByteArray& body, QVector<DatasetOffer>* datasets,
                   QStringList* problems, QString* problem) {
    const QJsonDocument document = QJsonDocument::fromJson(body);
    const QJsonValue list = document.object().value(QLatin1String("datasets"));
    if (!list.isArray()) {
        if (problem) *problem = QStringLiteral("服务器返回的地图列表无法识别");
        return false;
    }
    for (const auto& value : list.toArray()) {
        contracts::OfflinePackageInfo info;
        QString reason;
        if (datasetFromJson(value.toObject(), &info, &reason)) {
            DatasetOffer offer{info, tileInfoFromJson(value.toObject().value(QLatin1String("tiles")).toObject()),
                               vectorTileInfoFromJson(value.toObject().value(QLatin1String("vectorTiles")).toObject())};
            if (const auto modes = value.toObject().value(QLatin1String("routeModes")); modes.isArray()) {
                offer.routeModes.clear();
                for (const auto& mode : modes.toArray()) if (isRouteMode(mode.toString())) offer.routeModes.append(mode.toString());
            }
            datasets->append(offer);
        } else if (problems) problems->append(QStringLiteral("%1：%2").arg(value.toObject().value(QLatin1String("id")).toString().left(64), reason));
    }
    return true;
}

}  // namespace p1::protocol
