#pragma once

#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace p1::ui {
class Theme;
QLabel* label(const QString& text, const char* role = "body", QWidget* parent = nullptr);
QLabel* badge(const QString& text, const char* tone = "info", QWidget* parent = nullptr);
QPushButton* button(const QString& text, bool primary = false, QWidget* parent = nullptr);
QWidget* scrollable(QWidget* content);

// 切角按钮。外观取动态属性 variant：
//   "primary" 蓝色渐变，每个区域最多一个；"danger" 错误色文字；"link" 只有品牌色文字；
//   "chrome" 深色条上的描边按钮；未设置为普通描边按钮。
// iconName 按主题与状态取色；setIcon() 设置的图标原样绘制。
class CutButton : public QPushButton {
public:
    explicit CutButton(const QString& text = {}, QWidget* parent = nullptr);
    void setIconName(const QString& name) { iconName_ = name; updateGeometry(); update(); }
    // 在按钮下缘显示往返的进度条，并按禁用处理点击。
    void setBusy(bool busy);
    bool busy() const { return timer_ != 0; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    void timerEvent(QTimerEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool hitButton(const QPoint& at) const override { return !timer_ && QPushButton::hitButton(at); }

private:
    QString variant() const { return property("variant").toString(); }
    QString iconName_;
    int timer_ = 0;
    double phase_ = 0;
};

// 只有图标（可带短文字）的按钮：深色条或浅色面板上使用，悬停时显示底色。
class IconButton : public QPushButton {
public:
    enum class Tone { Panel, Chrome };
    IconButton(const QString& icon, const QString& name, Tone tone, QWidget* parent = nullptr);
    void setIconName(const QString& icon) { iconName_ = icon; update(); }
    QString iconName() const { return iconName_; }
    void setAccented(bool on) { accented_ = on; update(); }  // 用强调色绘制
    void setFilled(bool on) { filled_ = on; update(); }      // 品牌色实底（聆听中、已选中）
    void setInk(const QColor& ink) { ink_ = ink; update(); }  // 覆盖默认颜色
    void setIconPixels(int size) { pixels_ = size; updateGeometry(); update(); }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QString iconName_;
    Tone tone_;
    QColor ink_;
    int pixels_ = 22;
    bool accented_ = false, filled_ = false;
};

// 列表行：图标 + 标题 + 说明 + 右侧文字。文字取 DisplayRole，第一行为标题，其余为说明。
class RowDelegate final : public QStyledItemDelegate {
public:
    static constexpr int kIconRole = Qt::UserRole + 100;  // 图标名
    static constexpr int kMetaRole = Qt::UserRole + 101;  // 右侧文字
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};

class Card final : public QFrame {
public:
    explicit Card(Theme& theme, QWidget* parent = nullptr);
    QVBoxLayout* body() const { return body_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QVBoxLayout* body_;
};
}
