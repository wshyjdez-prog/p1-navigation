#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QVector>
#include <algorithm>

namespace p1::renderer {
struct RoadStroke {
    QPainterPath path;
    qreal width;
    QColor fill;
    QColor edge={}; // casing of this road; invalid: the common edge colour
    qreal casing=1e9; // upper limit for this road's casing (both sides)
};

// Complete the casing layer before painting any road interior. Otherwise a
// later way's rounded casing becomes a visible bar/ring inside an earlier way.
inline void paintRoads(QPainter& painter,const QVector<RoadStroke>& roads,QColor edge,qreal casing=2) {
    painter.save();painter.setBrush(Qt::NoBrush);
    if(casing>0) for(const auto& road:roads) {
        painter.setPen(QPen(road.edge.isValid()?road.edge:edge,road.width+std::min(casing,road.casing),Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        painter.drawPath(road.path);
    }
    for(const auto& road:roads) {
        painter.setPen(QPen(road.fill,road.width,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        painter.drawPath(road.path);
    }
    painter.restore();
}
}
