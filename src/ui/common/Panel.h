#pragma once
// 控件轮廓，以及地图上的浮层面板。
#include <QPainterPath>
#include <QPixmap>
#include <QWidget>

class QPainter;

namespace p1::ui {
struct Colors;
// 圆角分三类（design.md 第 5 节）：胶囊、固定圆角，以及按外层算出的同心圆角 inside()。
// radius 超过短边一半时成为胶囊，正方形时成为圆。样式表也用这几个数。
struct Shape { double radius = 0; };
inline constexpr Shape kPill{999};   // 搜索框、状态、地图气泡：一行读完的内容；图标按钮是圆
inline constexpr Shape kSheet{28};   // 浮层与卡片
inline constexpr Shape kBlock{20};   // 卡片里的独立块：列表框、多行文字、主题小样；菜单
inline constexpr Shape kField{14};   // 表单里的输入框
inline constexpr Shape kButton{10};  // 文字按钮：小圆角矩形，靠渐变分主次
// 嵌在 outer 里、四周相距 inset 的内层：两条圆弧同心，间距处处相等。离得远时不小于 least。
constexpr Shape inside(const Shape& outer, double inset, double least = 10) {
    return {outer.radius - inset > least ? outer.radius - inset : least};
}
// 连续圆角：直边到弧顶之间曲率逐渐变化，不像普通圆角那样在相接处突变。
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
