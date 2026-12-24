#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QContextMenuEvent>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>

namespace p1::ui {
QPainterPath cutPath(const QRectF& r, double tr, double bl, double radius) {
    const double most = std::min(r.width(), r.height()) / 2;
    tr = std::min(tr, most); bl = std::min(bl, most); radius = std::min(radius, most);
    QPainterPath path(QPointF(r.left() + radius, r.top()));
    if (tr > 0) { path.lineTo(r.right() - tr, r.top()); path.lineTo(r.right(), r.top() + tr); }
    else { path.lineTo(r.right() - radius, r.top()); path.quadTo(r.right(), r.top(), r.right(), r.top() + radius); }
    path.lineTo(r.right(), r.bottom() - radius);
    path.quadTo(r.right(), r.bottom(), r.right() - radius, r.bottom());
    if (bl > 0) { path.lineTo(r.left() + bl, r.bottom()); path.lineTo(r.left(), r.bottom() - bl); }
    else { path.lineTo(r.left() + radius, r.bottom()); path.quadTo(r.left(), r.bottom(), r.left(), r.bottom() - radius); }
    path.lineTo(r.left(), r.top() + radius);
    path.quadTo(r.left(), r.top(), r.left() + radius, r.top());
    path.closeSubpath();
    return path;
}

void paintPanelShadow(QPainter& p, const QRectF& rect, double tr, double bl, bool dark) {
    p.save();
    p.setPen(Qt::NoPen);
    // 由外到内叠加的淡色轮廓，近似模糊半径 kPanelShadow 的阴影。
    constexpr int steps = 6;
    for (int i = 0; i < steps; ++i) {
        const double grow = (kPanelShadow - 3) * (1 - double(i) / steps);
        p.setBrush(QColor(12, 34, 58, dark ? 13 : 8));
        p.drawPath(cutPath(rect.adjusted(-grow, -grow + 3, grow, grow + 2), tr + grow * .6, bl + grow * .6, 4 + grow));
    }
    p.restore();
}

Panel::Panel(PanelTone tone, QWidget* parent) : QWidget(parent), tone_(tone) {
    setAttribute(Qt::WA_NoSystemBackground);
}

void Panel::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = body();
    paintPanelShadow(p, r, topRight_, bottomLeft_, tone_ == PanelTone::Dark);
    const auto path = cutPath(r, topRight_, bottomLeft_);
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
    if (outline_.isValid()) p.setPen(QPen(outline_, 2));
    p.drawPath(path);
    if (accentHeight_ > 0) p.fillRect(QRectF(r.left(), r.top() + accentTop_, 4, accentHeight_), accent_);
}
void Panel::mousePressEvent(QMouseEvent* e) { e->accept(); }
void Panel::mouseReleaseEvent(QMouseEvent* e) { e->accept(); }
void Panel::mouseMoveEvent(QMouseEvent* e) { e->accept(); }
void Panel::mouseDoubleClickEvent(QMouseEvent* e) { e->accept(); }
void Panel::wheelEvent(QWheelEvent* e) { e->accept(); }
void Panel::contextMenuEvent(QContextMenuEvent* e) { e->accept(); }
}  // namespace p1::ui
