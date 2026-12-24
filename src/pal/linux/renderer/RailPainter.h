#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QVector>
#include <algorithm>
#include <cmath>

namespace p1::renderer {
// Railway symbol: a dark line with light gaps ("black and white" line). Tracks
// below ground are a faint dashed line, sidings and yards a faint plain one.
struct RailStroke {
    enum class Style { Line, Banded, Dashed };
    QVector<QPointF> points; // tile pixels
    Style style = Style::Line;
    qreal width = 1;
    qreal band = 6;          // length of one dark or light band, in pixels
};

// Every second band of the line. Bands are cut where the dominant map axis
// crosses multiples of the band length counted from the level's origin, not
// along the line: parallel tracks, consecutive ways and neighbouring tiles then
// agree without knowing each other. origin: the tile's position on that grid.
inline QPainterPath railBands(const QVector<QPointF>& points, QPointF origin, qreal band, const QRectF& visible) {
    QPainterPath path;
    if (band <= 0) return path;
    const qreal pitch = band / 1.2; // bands are 1 to 1.41 pitches long depending on direction
    QPointF pen(1e18, 1e18);
    for (int i = 1; i < points.size(); ++i) {
        const QPointF a = points[i - 1], b = points[i], d = b - a;
        if (std::max(a.x(), b.x()) < visible.left() || std::min(a.x(), b.x()) > visible.right() ||
            std::max(a.y(), b.y()) < visible.top() || std::min(a.y(), b.y()) > visible.bottom()) continue;
        const bool alongX = std::abs(d.x()) >= std::abs(d.y());
        const qreal from = alongX ? a.x() + origin.x() : a.y() + origin.y(), length = alongX ? d.x() : d.y();
        if (length == 0) continue;
        // Part of the segment inside the visible range of that axis.
        const qreal low = (alongX ? visible.left() - a.x() : visible.top() - a.y()) / length,
                    high = (alongX ? visible.right() - a.x() : visible.bottom() - a.y()) / length;
        qreal t = std::clamp(std::min(low, high), 0., 1.);
        const qreal last = std::clamp(std::max(low, high), 0., 1.);
        qint64 index = qint64(std::floor((from + length * t) / pitch));
        // Standing exactly on a boundary and moving down belongs to the band below.
        if (length < 0 && (from + length * t) == index * pitch) --index;
        while (t < last) {
            const qreal edge = (length > 0 ? index + 1 : index) * pitch;
            const qreal next = std::min(last, (edge - from) / length);
            if ((index & 1) == 0 && next > t) {
                const QPointF start = a + d * t, end = a + d * next;
                if (std::abs(pen.x() - start.x()) + std::abs(pen.y() - start.y()) > 1e-6) path.moveTo(start);
                path.lineTo(end); pen = end;
            }
            t = std::max(t, next);
            index += length > 0 ? 1 : -1;
        }
    }
    return path;
}

inline void paintRails(QPainter& painter, const QVector<RailStroke>& rails, QPointF origin, const QRectF& visible,
                       QColor line, QColor gap) {
    painter.save(); painter.setBrush(Qt::NoBrush);
    QColor faint = line; faint.setAlphaF(.55f);
    // All dark lines first: a neighbouring track must not cover light bands.
    for (const auto& rail : rails) {
        if (rail.style == RailStroke::Style::Dashed) {
            painter.setPen(QPen(faint, rail.width, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
            painter.drawPath(railBands(rail.points, origin, rail.band, visible));
            continue;
        }
        painter.setPen(QPen(rail.style == RailStroke::Style::Line ? faint : line, rail.width, Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
        painter.drawPolyline(rail.points.constData(), int(rail.points.size()));
    }
    for (const auto& rail : rails) {
        if (rail.style != RailStroke::Style::Banded) continue;
        painter.setPen(QPen(gap, std::max(.6, rail.width - 1.4), Qt::SolidLine, Qt::FlatCap, Qt::RoundJoin));
        painter.drawPath(railBands(rail.points, origin, rail.band, visible));
    }
    painter.restore();
}
}
