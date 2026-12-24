#pragma once
// 接口字段与 JSON 互相转换的小函数，只供 src/protocol 使用。
#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointF>
#include <QString>

#include <cmath>

namespace p1::protocol::json {

inline QString text(const QJsonObject& o, const char* key, int limit) { return o.value(QLatin1String(key)).toString().left(limit); }
inline QByteArray compact(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
// 7 位小数约 1 厘米，足够且让两端得到完全相同的数值。
inline double rounded(double degrees) { return std::round(degrees * 1e7) / 1e7; }
inline double tenth(double metres) { return std::round(metres * 10) / 10; }
inline QJsonObject point(QPointF p) { return {{"latitude", rounded(p.y())}, {"longitude", rounded(p.x())}}; }
inline bool readPoint(const QJsonValue& value, QPointF* out) {
    const auto o = value.toObject();
    const auto lat = o.value(QLatin1String("latitude")), lon = o.value(QLatin1String("longitude"));
    if (!lat.isDouble() || !lon.isDouble() || !(std::abs(lat.toDouble()) <= 90) || !(std::abs(lon.toDouble()) <= 180)) return false;
    *out = QPointF(lon.toDouble(), lat.toDouble());
    return true;
}
inline bool readObject(const QByteArray& body, QJsonObject* out, QString* problem) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(body, &error);
    if (error.error == QJsonParseError::NoError && document.isObject()) { *out = document.object(); return true; }
    if (problem) *problem = QStringLiteral("内容不是合法的 JSON 对象");
    return false;
}
inline bool wrong(QString* problem, const char* field) {
    if (problem) *problem = QStringLiteral("字段 %1 缺失或不合法").arg(QLatin1String(field));
    return false;
}

}  // namespace p1::protocol::json
