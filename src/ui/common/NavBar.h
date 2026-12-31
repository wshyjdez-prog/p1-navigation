#pragma once
// 底部深色导航条：左侧当前地图，中间主要页面，右侧语音助手。
#include <QHBoxLayout>
#include <QPushButton>

class QPainter;

namespace p1::ui {
// 选中页面的光：底边一条亮线，向上照出下窄上宽的梯形。主题小样也用它。
void paintNavLight(QPainter& painter, const QRectF& rect, const QColor& light);

class NavButton final : public QPushButton {
public:
    NavButton(const QString& icon, const QString& text, QWidget* parent = nullptr);
    // 跟在文字后面的小字；设置后靠左排列，过长时省略。
    void setDetail(const QString& detail) { detail_ = detail; updateGeometry(); update(); }
    void setAccented(bool on) { accented_ = on; update(); }
    void setDisc(bool on) { disc_ = on; updateGeometry(); update(); }  // 图标下面加圆底，与页面按钮区分
    void setCompact(bool on) { compact_ = on; updateGeometry(); update(); }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int iconRoom() const, padding() const;
    QString iconName_, detail_;
    bool accented_ = false, compact_ = false, disc_ = false;
};

class NavBar final : public QWidget {
public:
    static constexpr int kHeight = 78;
    explicit NavBar(QWidget* parent = nullptr);
    NavButton* place() const { return place_; }
    NavButton* assistant() const { return assistant_; }
    void add(NavButton* button);
    void setCompact(bool on);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QHBoxLayout* row_;
    NavButton *place_, *assistant_;
    QList<NavButton*> pages_;
};
}
