#pragma once
// 切角面板：右上、左下斜切，其余为小圆角，外带柔和阴影。地图上的浮层都用它，
// 卡片与按钮共用同一轮廓。
#include <QBrush>
#include <QColor>
#include <QPainterPath>
#include <QWidget>

class QPainter;

namespace p1::ui {
QPainterPath cutPath(const QRectF& rect, double topRight, double bottomLeft, double radius = 4);
// 在 path 周围画阴影；调用方须在四周留出 kPanelShadow 像素。
inline constexpr int kPanelShadow = 12;
void paintPanelShadow(QPainter& painter, const QRectF& rect, double topRight, double bottomLeft, bool dark);

enum class PanelTone { Light, Dark };

// 可见部分比控件四周各小 kPanelShadow。用 place() 按可见部分定位。
class Panel : public QWidget {
public:
    explicit Panel(PanelTone tone, QWidget* parent = nullptr);
    void setCuts(double topRight, double bottomLeft) { topRight_ = topRight; bottomLeft_ = bottomLeft; update(); }
    // 有效时用这种颜色描边（搜索框获得焦点）。
    void setOutline(const QColor& colour) { outline_ = colour; update(); }
    // 左边缘的强调条，y 与高度相对可见部分；高度为 0 时不画。
    void setAccent(const QColor& colour, int top, int height) { accent_ = colour; accentTop_ = top; accentHeight_ = height; update(); }
    void place(const QRect& visible) { setGeometry(visible.adjusted(-kPanelShadow, -kPanelShadow, kPanelShadow, kPanelShadow)); }
    void moveTo(QPoint visibleTopLeft) { move(visibleTopLeft - QPoint(kPanelShadow, kPanelShadow)); }
    QRect visible() const { return geometry().adjusted(kPanelShadow, kPanelShadow, -kPanelShadow, -kPanelShadow); }
    QRectF body() const { return QRectF(rect()).adjusted(kPanelShadow, kPanelShadow, -kPanelShadow, -kPanelShadow); }
    PanelTone tone() const { return tone_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    // 面板下面是地图：点击、滚轮不能穿过去。
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    PanelTone tone_;
    double topRight_ = 14, bottomLeft_ = 14;
    QColor outline_, accent_;
    int accentTop_ = 0, accentHeight_ = 0;
};
}
