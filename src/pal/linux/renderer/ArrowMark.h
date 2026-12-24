#pragma once
// 双色箭头：地图上的车辆、“我的位置”和应用标志共用。只有内联函数，界面公共库也可直接包含。
#include <QPainter>
#include <QPolygonF>

namespace p1::renderer {
// 以 centre 为中心、朝上；左右两半颜色不同，下缘内凹。outline 有效时先描边。
inline void paintArrowMark(QPainter& p, QPointF c, double size, const QColor& left, const QColor& right,
                           const QColor& outline = {}, double width = 0) {
    const QPointF tip(c.x(), c.y() - size * .58), l(c.x() - size * .46, c.y() + size * .48), r(c.x() + size * .46, c.y() + size * .48), notch(c.x(), c.y() + size * .24);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (outline.isValid() && width > 0) {
        p.setPen(QPen(outline, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(outline);
        p.drawPolygon(QPolygonF({tip, r, notch, l}));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(left);
    p.drawPolygon(QPolygonF({tip, notch, l}));
    p.setBrush(right);
    p.drawPolygon(QPolygonF({tip, r, notch}));
    p.restore();
}
}
