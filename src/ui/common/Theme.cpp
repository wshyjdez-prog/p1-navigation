#include "ui/common/Theme.h"
#include "ui/common/Components.h"
#include "ui/common/Panel.h"

#include "ui/common/Icons.h"
#include "ui/common/MapFont.h"

#include <QApplication>
#include <QPalette>

#include <algorithm>

// 资源编进静态库，链接器不会自动保留，必须显式登记一次。
static void registerUiResources() { Q_INIT_RESOURCE(ui); }

namespace p1::ui {
namespace {
const ThemeInfo* find(const QString& id, bool dark) {
    for (const auto& t : themes()) if (t.id == id && t.dark == dark) return &t;
    return nullptr;
}
const ThemeInfo* first(bool dark) {
    return &*std::find_if(themes().cbegin(), themes().cend(), [dark](const ThemeInfo& t) { return t.dark == dark; });
}
const Theme* currentTheme = nullptr;
}

const Colors& themeColors() { return currentTheme ? currentTheme->colors() : first(false)->colors; }
bool themeIsDark() { return currentTheme && currentTheme->isDark(); }

Theme::Theme(QObject* parent) : QObject(parent), used_{first(false), first(true)} { registerUiResources(); }
Theme::~Theme() { if (currentTheme == this) currentTheme = nullptr; }

void Theme::use(const ThemeInfo* light, const ThemeInfo* dark, bool useDark) {
    const auto* before = &current();
    if (light) used_[0] = light;
    if (dark) used_[1] = dark;
    dark_ = useDark;
    if (&current() == before) return;
    apply(*qApp);
    emit changed();
}
void Theme::setDark(bool dark) { use(nullptr, nullptr, dark); }
void Theme::select(const QString& id) {
    if (const auto* light = find(id, false)) use(light, nullptr, false);
    else if (const auto* dark = find(id, true)) use(nullptr, dark, true);
}
void Theme::restore(const QString& light, const QString& dark, bool useDark) { use(find(light, false), find(dark, true), useDark); }

void Theme::apply(QApplication& app) {
    currentTheme = this;
    stylePopups(app);
    app.setAttribute(Qt::AA_DontShowIconsInMenus);  // 输入框右键菜单会带上系统图标，其他菜单都没有
    const auto& c = colors();
    app.setFont(defaultFont());
    QPalette palette;
    palette.setColor(QPalette::Window, QColor(c.canvas));
    palette.setColor(QPalette::WindowText, QColor(c.text));
    palette.setColor(QPalette::Base, QColor(c.raised));
    palette.setColor(QPalette::AlternateBase, QColor(c.surface));
    palette.setColor(QPalette::Text, QColor(c.text));
    palette.setColor(QPalette::Button, QColor(c.raised));
    palette.setColor(QPalette::ButtonText, QColor(c.text));
    palette.setColor(QPalette::Highlight, QColor(c.primary));
    palette.setColor(QPalette::HighlightedText, QColor(c.onPrimary));
    palette.setColor(QPalette::PlaceholderText, QColor(c.placeholder));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor(c.disabled));
    app.setPalette(palette);

    // 按钮、卡片、导航项由 Components 自绘；这里是其余标准控件。圆角与 Panel.h 共用一组数；
    // 列表、菜单里的一行离外框 7（边线 1、内边距 6）。下拉列表弹出时盖住下拉框，两者圆角相同。样式表只会画圆弧，20 以内与连续圆角最多差 0.7 像素。
    QString qss = QString::fromUtf8(R"(
        QWidget { color: @text; }
        QMainWindow, QWidget#canvas { background: @canvas; }
        QLabel { background: transparent; border: none; }
        QLabel[role="pageTitle"] { font-size: 26px; font-weight: 700; }
        QLabel[role="sectionTitle"] { font-size: 19px; font-weight: 700; }
        QLabel[role="cardTitle"] { font-size: 16px; font-weight: 700; }
        QLabel[role="metric"] { font-size: 32px; font-weight: 700; }
        QLabel[role="secondary"], QLabel[role="caption"] { color: @secondary; }
        QLabel[role="caption"] { font-size: 12px; }
        QLabel[role="keycap"] { font-size: 12px; font-weight: 700; padding: 3px 9px; background: @raised; border: 1px solid @control; border-bottom-width: 2px; border-radius: 6px; }
        QLabel[badge] { border-radius: 13px; padding: 5px 12px; font-size: 12px; }
        QLabel[badge="info"] { color: @info; background: @infoBg; }
        QLabel[badge="warning"] { color: @warning; background: @warningBg; }
        QLabel[badge="error"] { color: @error; background: @errorBg; }
        QLabel[badge="success"] { color: @success; background: @successBg; }
        QLabel[tone="muted"] { color: @secondary; }
        QLabel[tone="brand"] { color: @primary; }
        QLabel[tone="chrome"] { color: @chromeText; }
        QLabel[tone="chromeMuted"] { color: @chromeMuted; }
        QLabel[tone="chromeAccent"] { color: @chromeAccent; }
        QPushButton { background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 @raised, stop:1 @hover); border: 1px solid @control; border-radius: @buttonRadius; padding: 0 20px; font-weight: 600; }
        QDialogButtonBox QPushButton { min-height: 38px; min-width: 64px; }
        QPushButton:hover { background: @hover; border-color: @primary; }
        QPushButton:pressed { background: @selected; }
        QPushButton:focus { border: 2px solid @focus; }
        QPushButton:disabled { color: @disabled; background: @surface; border-color: @border; }
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background: @raised; color: @text; border: 1px solid @control;
            border-radius: @fieldRadius; min-height: 40px; padding: 0 14px; selection-background-color: @primary; selection-color: @onPrimary; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus { border: 2px solid @focus; min-height: 38px; padding: 0 13px; }
        QLineEdit[bare="true"], QLineEdit[bare="true"]:focus { background: transparent; border: none; border-radius: 0; padding: 0; min-height: 30px; }
        QComboBox::drop-down { border: none; width: 30px; }
        QComboBox::down-arrow { image: url(@arrow); width: 12px; height: 12px; }
        QComboBox QAbstractItemView { background: @raised; color: @text; border: 1px solid @border; border-radius: @fieldRadius; padding: 6px; outline: 0; selection-background-color: @selected; selection-color: @text; }
        QComboBox QAbstractItemView::item { min-height: 36px; padding: 0 10px; border-radius: @fieldInnerRadius; }
        QComboBox QAbstractItemView::item:selected { background: @selected; color: @text; }
        QProgressBar { border: none; border-radius: 4px; background: @selected; max-height: 8px; min-height: 8px; }
        QProgressBar::chunk { background: @primary; border-radius: 4px; }
        QListWidget { background: @raised; border: 1px solid @border; border-radius: @blockRadius; padding: 6px; outline: 0; }
        QListWidget:focus { border: 2px solid @focus; padding: 5px; }
        QListWidget[bare="true"], QListWidget[bare="true"]:focus { background: transparent; border: none; border-radius: 0; padding: 0; }
        QListWidget::item { min-height: 50px; padding: 0 12px; border: none; border-radius: @innerRadius; background: transparent; }
        QListWidget::item:hover { background: @hover; }
        QListWidget::item:selected { background: @selected; color: @text; }
        QTabWidget::pane { border: none; background: transparent; }
        QTabBar::tab { background: transparent; color: @secondary; padding: 9px 18px; margin: 0 6px 8px 0; font-weight: 600; border-radius: @buttonRadius; }
        QTabBar::tab:hover { background: @hover; }
        QTabBar::tab:selected { color: @primary; background: @selected; }
        QScrollArea { border: none; background: transparent; }
        QScrollArea > QWidget > QWidget { background: transparent; }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
        QScrollBar::handle:vertical { background: @control; border-radius: 5px; min-height: 32px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QToolTip { background: @raised; color: @text; border: 1px solid @control; border-radius: @buttonRadius; padding: 7px 10px; }
        QMenu { background: @raised; color: @text; border: 1px solid @border; border-radius: @blockRadius; padding: 6px; }
        QMenu::item { padding: 9px 26px 9px 14px; border-radius: @innerRadius; }
        QMenu::item:selected { background: @selected; }
        QMenu::item:disabled { color: @disabled; }
        QMenu::indicator { width: 14px; height: 14px; margin-left: 8px; }
        QMenu::separator { height: 1px; background: @border; margin: 4px 10px; }
        QDialog { background: @canvas; }
        QCheckBox { spacing: 10px; min-height: 40px; border: 2px solid transparent; border-radius: 12px; }
        QCheckBox:focus { border-color: @focus; }
        QCheckBox::indicator { width: 18px; height: 18px; border: 1px solid @control; border-radius: 6px; background: @raised; }
        QCheckBox::indicator:checked { background: @primary; border-color: @primary; image: url(@check); }
        QCheckBox::indicator:disabled { border-color: @border; background: @surface; }
        QCheckBox::indicator:checked:disabled { background: @disabled; border-color: @disabled; }
    )");
    const auto px = [](const Shape& shape) { return QString::number(shape.radius) + "px"; };
    const QList<QPair<QString, QString>> substitutions = {
        {"blockRadius", px(kBlock)}, {"innerRadius", px(inside(kBlock, 7))}, {"fieldRadius", px(kField)}, {"buttonRadius", px(kButton)}, {"fieldInnerRadius", px(inside(kField, 7, 7))},
        {"chromeAccent", c.chromeAccent}, {"chromeMuted", c.chromeMuted}, {"chromeText", c.chromeText},
        {"onPrimary", c.onPrimary},
        {"placeholder", c.placeholder}, {"secondary", c.secondary}, {"disabled", c.disabled},
        {"errorBg", c.errorBg}, {"successBg", c.successBg}, {"warningBg", c.warningBg}, {"infoBg", c.infoBg},
        {"error", c.error}, {"success", c.success}, {"warning", c.warning}, {"info", c.info},
        {"selected", c.selected}, {"surface", c.surface}, {"canvas", c.canvas}, {"raised", c.raised},
        {"primary", c.primary}, {"control", c.control}, {"border", c.border}, {"hover", c.hover},
        {"focus", c.focus}, {"text", c.text},
        {"check", dark_ ? QStringLiteral(":/p1/check-dark.png") : QStringLiteral(":/p1/check-light.png")},
        {"arrow", dark_ ? QStringLiteral(":/p1/chevron-down-dark.png") : QStringLiteral(":/p1/chevron-down-light.png")}
    };
    for (const auto& pair : substitutions) qss.replace("@" + pair.first, pair.second);
    app.setStyleSheet(qss);
}
}
