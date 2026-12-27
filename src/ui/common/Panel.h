#pragma once
// 控件轮廓，以及地图上的浮层面板。
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>

class QPainter;

namespace p1::ui {
struct Colors;
// 轮廓按用途取用（design.md 第 5 节）。radius 超过短边一半时成为胶囊，正方形时成为圆；
// cut 大于 0 时右上、左下改为斜切，只用于驾驶指示。
struct Shape { double radius = 0, cut = 0; };
inline constexpr Shape kPill{999};         // 输入、按钮、状态：点得到或一行读完的内容
inline constexpr Shape kSheet{22};         // 面板与卡片：需要停下来读的内容
inline constexpr Shape kTile{14};          // 面板里的选项、列表行
inline constexpr Shape kSign{10, 24};      // 转向卡、车道：像路牌一样，与其他浮层一眼可分
inline constexpr Shape kSignTile{8, 16};   // 路牌里的图标底
QPainterPath shapePath(const QRectF& rect, const Shape& shape);
// 在轮廓周围画阴影；调用方须在四周留出 kPanelShadow 像素。
inline constexpr int kPanelShadow = 12;
void paintPanelShadow(QPainter& painter, const QRectF& rect, const Shape& shape, bool dark);

enum class PanelTone { Light, Dark };

// 可见部分比控件四周各小 kPanelShadow。用 place() 按可见部分定位。
class Panel : public QWidget {
public:
    explicit Panel(PanelTone tone, QWidget* parent = nullptr);
    void setShape(const Shape& shape) { shape_ = shape; ground_ = {}; update(); }
    // 用主题的焦点颜色描边（搜索框获得焦点）。
    void setFocusRing(bool on) { focusRing_ = on; ground_ = {}; update(); }
    void place(const QRect& visible) { setGeometry(visible.adjusted(-kPanelShadow, -kPanelShadow, kPanelShadow, kPanelShadow)); }
    void moveTo(QPoint visibleTopLeft) { move(visibleTopLeft - QPoint(kPanelShadow, kPanelShadow)); }
    QRect visible() const { return geometry().adjusted(kPanelShadow, kPanelShadow, -kPanelShadow, -kPanelShadow); }
    QRectF body() const { return QRectF(rect()).adjusted(kPanelShadow, kPanelShadow, -kPanelShadow, -kPanelShadow); }
    PanelTone tone() const { return tone_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    // 面板下面是地图：点击、滚轮不能穿过去。
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    void drawGround(QPainter& painter) const;
    PanelTone tone_;
    Shape shape_ = kSheet;
    bool focusRing_ = false;
    QPixmap ground_;                         // 画好的底和阴影
    const Colors* groundColors_ = nullptr;   // 画 ground_ 时的主题
};
}
