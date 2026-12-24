#pragma once
// 矢量瓦片（Mapbox Vector Tile 2.1，protobuf）的编码与解码。常见的开源地图控件可以直接使用。
// 坐标为瓦片内的整数，x 向右、y 向下，0 到 extent；超出瓦片的部分允许小于 0 或大于 extent。
// 只依赖 Qt Core；瓦片里放什么内容见 ui/map/MapVectorTile.h。
#include <QByteArray>
#include <QPoint>
#include <QString>
#include <QVariantHash>
#include <QVector>

namespace p1::protocol {

struct VectorFeature {
    enum Type { Point = 1, Line = 2, Polygon = 3 };
    quint64 id = 0;
    Type type = Point;
    // 点：每项一个点；线：每项一条线；面：第一项为外环，其余为洞，首尾不重复。
    // 面的环按规范要求的方向写入：在屏幕上看，外环顺时针，洞逆时针。
    QVector<QVector<QPoint>> parts;
    QVariantHash properties;  // 只支持 QString、bool、int、float、double
};
struct VectorLayer {
    QString name;
    int extent = 4096;
    QVector<VectorFeature> features;
};

QByteArray vectorTileBody(const QVector<VectorLayer>& layers);
// 忽略不认识的字段；内容损坏时返回 false 并说明原因。
bool parseVectorTile(const QByteArray& body, QVector<VectorLayer>* layers, QString* problem);

}  // namespace p1::protocol
