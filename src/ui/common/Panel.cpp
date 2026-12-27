#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QContextMenuEvent>
#include <QLineF>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>

namespace p1::ui {
QPainterPath shapePath(const QRectF& r, const Shape& shape) {
    QPainterPath path;
    const double most = std::min(r.width(), r.height()) / 2, radius = std::min(shape.radius, most), cut = std::min(shape.cut, most);
    if (cut <= 0) { path.addRoundedRect(r, radius, radius); return path; }
    // 六个顶点都磨圆，斜切两端磨得少一些；reach 为圆弧离顶点的距离。
    struct Corner { QPointF at; double reach; };
    const double soft = std::min(radius, cut * .4);
    const Corner corners[] = {{r.topLeft(), radius}, {{r.right() - cut, r.top()}, soft}, {{r.right(), r.top() + cut}, soft},
        {r.bottomRight(), radius}, {{r.left() + cut, r.bottom()}, soft}, {{r.left(), r.bottom() - cut}, soft}};
    const auto towards = [](QPointF from, QPointF to, double length) { QLineF line(from, to); line.setLength(length); return line.p2(); };
    for (int i = 0; i < 6; ++i) {
        const auto& corner = corners[i];
        const QPointF in = towards(corner.at, corners[(i + 5) % 6].at, corner.reach);
        if (i == 0) path.moveTo(in); else path.lineTo(in);
        path.quadTo(corner.at, towards(corner.at, corners[(i + 1) % 6].at, corner.reach));
    }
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
        p.drawPath(shapePath(rect.adjusted(-grow, -grow + 3, grow, grow + 2), {shape.radius + grow, shape.cut > 0 ? shape.cut + grow * .6 : 0}));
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
