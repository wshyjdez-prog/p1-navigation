#pragma once
// 主题选择：每套主题一张小样，点一下立即换。
#include "ui/common/Theme.h"

#include <QPushButton>

namespace p1::ui {
class ThemeSwatch final : public QPushButton {
public:
    explicit ThemeSwatch(const ThemeInfo& theme, QWidget* parent = nullptr);
    QSize sizeHint() const override { return {132, 134}; }
    QSize minimumSizeHint() const override { return {104, 134}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    const ThemeInfo& theme_;  // themes() 里的一项，一直有效
};

// 与 Theme 同步的一排小样；方向键可在其中移动。
class ThemePicker final : public QWidget {
public:
    explicit ThemePicker(Theme& theme, QWidget* parent = nullptr);
};
}  // namespace p1::ui
