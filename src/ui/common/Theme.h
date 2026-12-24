#pragma once

#include "ui/common/MapColors.h"

#include <QColor>
#include <QIcon>
#include <QObject>

class QApplication;

namespace p1::ui {
struct Colors {
    QString canvas, surface, raised, hover, selected;
    QString primary, primaryHover, primaryPressed, onPrimary;
    QString text, secondary, placeholder, disabled, border, control, focus;
    QString info, infoBg, success, successBg, warning, warningBg, error, errorBg;
    QString panel, panelEdge;                  // 地图上的浅色浮层
    QString actionFrom, actionTo;              // 主按钮渐变，文字恒为白色
    QString chromeFrom, chromeTo;              // 深色导航条、转向卡：两套主题相同
    QString chromeText, chromeMuted, chromeAccent, chromeActive;
    QString pin;                               // 目的地
};
// 自绘控件（按钮、面板、列表行）在绘制时读取当前主题，不各自保存颜色。
const Colors& themeColors();
bool themeIsDark();
// One application-owned theme. Changing it updates existing widgets in place.
class Theme final : public QObject {
    Q_OBJECT
public:
    explicit Theme(QObject* parent = nullptr);
    ~Theme() override;
    bool isDark() const { return dark_; }
    const Colors& colors() const { return colors_; }
    void apply(QApplication& app);
    void setDark(bool dark);
    QIcon icon(const QString& name) const;
signals:
    void changed();
private:
    bool dark_ = false;
    Colors colors_;
};
}
