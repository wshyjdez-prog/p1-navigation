#pragma once

#include "ui/common/MapColors.h"

#include <QObject>
#include <QVector>

class QApplication;

namespace p1::ui {
struct Colors {
    QString canvas, surface, raised, hover, selected;
    QString primary, onPrimary;
    QString text, secondary, placeholder, disabled, border, control, focus;
    QString info, infoBg, success, successBg, warning, warningBg, error, errorBg;
    QString panel, panelEdge;                  // 地图上的浅色浮层
    QString actionFrom, actionTo, onAction;    // 主按钮、转向图标和可用车道的渐变，以及上面的文字
    QString chromeFrom, chromeTo;              // 导航条、转向卡等深色条：浅色主题里也是深色
    QString chromeText, chromeMuted, chromeAccent, chromeActive;
    QString pin;                               // 目的地
};
// 一套界面主题。id 写入偏好，不随显示名称改变。地图底图只分浅色和深色，取 dark。
struct ThemeInfo {
    QString id, name, note;
    bool dark = false;
    Colors colors;
};
const QVector<ThemeInfo>& themes();  // 浅色在前；每类的第一套为默认

// 自绘控件（按钮、面板、列表行）在绘制时读取当前主题，不各自保存颜色。
const Colors& themeColors();
bool themeIsDark();
// One application-owned theme. Changing it updates existing widgets in place.
class Theme final : public QObject {
    Q_OBJECT
public:
    explicit Theme(QObject* parent = nullptr);
    ~Theme() override;
    const ThemeInfo& current() const { return *used_[dark_]; }
    bool isDark() const { return dark_; }
    const Colors& colors() const { return current().colors; }
    void apply(QApplication& app);
    void select(const QString& id);  // 未知的 id 不改变主题
    // 在最近用过的浅色主题和深色主题之间切换。
    void setDark(bool dark);
    const ThemeInfo& lastUsed(bool dark) const { return *used_[dark]; }
    // 按保存的偏好恢复；未知的 id 保持原来的选择。
    void restore(const QString& light, const QString& dark, bool useDark);
signals:
    void changed();
private:
    void use(const ThemeInfo* light, const ThemeInfo* dark, bool useDark);
    bool dark_ = false;
    const ThemeInfo* used_[2];
};
}
