#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QContextMenuEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace p1::ui {

QPainterPath shapePath(const QRectF& r, const Shape& shape) {
    const double room = std::min(r.width(), r.height()) / 2, radius = std::min(shape.radius, room);
    // 每个角一段三次曲线，从离角 1.6 倍半径处开始弯（普通圆角是 1 倍），短边放不下时提前；成为胶囊时就是半圆。
    // 两个控制点都在直边上，离角 pull，这个距离使弧顶与同半径的圆弧重合。
    const double reach = std::min(1.6 * radius, room), pull = (8 * (1 - std::sqrt(.5)) * radius - reach) / 3;
    const double left = r.left(), top = r.top(), right = r.right(), bottom = r.bottom();
    QPainterPath path(QPointF(right - reach, top));
    path.cubicTo(right - pull, top, right, top + pull, right, top + reach);
    path.lineTo(right, bottom - reach);
    path.cubicTo(right, bottom - pull, right - pull, bottom, right - reach, bottom);
    path.lineTo(left + reach, bottom);
    path.cubicTo(left + pull, bottom, left, bottom - pull, left, bottom - reach);
    path.lineTo(left, top + reach);
    path.cubicTo(left, top + pull, left + pull, top, left + reach, top);
    path.closeSubpath();
    return path;
}

void paintPanelShadow(QPainter& p, const QRectF& rect, const Shape& shape, bool dark) {
    p.save();
    p.setPen(Qt::NoPen);
    // 由外到内叠加的淡色轮廓，近似模糊半径 kPanelShadow 的阴影。
    constexpr int steps = 6;
    for (int i = 0; i < steps; ++i) {
        const double grow = (kPanelShadow - 3) * (1 - double(i) / steps);
        p.setBrush(QColor(12, 34, 58, dark ? 13 : 8));
        p.drawPath(shapePath(rect.adjusted(-grow, -grow + 3, grow, grow + 2), {shape.radius + grow}));
    }
    p.restore();
}

Panel::Panel(PanelTone tone, QWidget* parent) : QWidget(parent), tone_(tone) {
    setAttribute(Qt::WA_NoSystemBackground);
}

void Panel::paintEvent(QPaintEvent*) {
    // 地图每更新一帧，上面的浮层都要重画，而底和阴影占其中大半：大小、轮廓或主题变了才重新画。
    const double ratio = devicePixelRatioF();
    const QSize pixels = (QSizeF(size()) * ratio).toSize();
    if (ground_.size() != pixels || groundColors_ != &themeColors()) {
        ground_ = QPixmap(pixels);
        ground_.setDevicePixelRatio(ratio);
        ground_.fill(Qt::transparent);
        groundColors_ = &themeColors();
        QPainter p(&ground_);
        drawGround(p);
    }
    QPainter(this).drawPixmap(0, 0, ground_);
}
void Panel::hideEvent(QHideEvent* e) {
    ground_ = {};
    QWidget::hideEvent(e);
}

void Panel::drawGround(QPainter& p) const {
    const auto& c = themeColors();
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = body();
    paintPanelShadow(p, r, shape_, tone_ == PanelTone::Dark);
    const auto path = shapePath(r, shape_);
    if (tone_ == PanelTone::Dark) {
        QLinearGradient fill(r.topLeft(), r.bottomRight());
        fill.setColorAt(0, QColor(c.chromeFrom));
        fill.setColorAt(1, QColor(c.chromeTo));
        p.setBrush(fill);
        p.setPen(QPen(QColor(255, 255, 255, 38), 1));
    } else {
        QColor fill(c.panel);
        fill.setAlpha(246);
        p.setBrush(fill);
        p.setPen(QPen(QColor(c.panelEdge), 1));
    }
    if (focusRing_) p.setPen(QPen(QColor(c.focus), 2));
    p.drawPath(path);
}
void Panel::mousePressEvent(QMouseEvent* e) { e->accept(); }
void Panel::mouseReleaseEvent(QMouseEvent* e) { e->accept(); }
void Panel::mouseMoveEvent(QMouseEvent* e) { e->accept(); }
void Panel::mouseDoubleClickEvent(QMouseEvent* e) { e->accept(); }
void Panel::wheelEvent(QWheelEvent* e) { e->accept(); }
void Panel::contextMenuEvent(QContextMenuEvent* e) { e->accept(); }
}  // namespace p1::ui
