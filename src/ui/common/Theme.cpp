#include "ui/common/Theme.h"

#include "ui/common/Icons.h"
#include "ui/common/MapFont.h"

#include <QApplication>
#include <QPalette>

// 资源编进静态库，链接器不会自动保留，必须显式登记一次。
static void registerUiResources() { Q_INIT_RESOURCE(ui); }

namespace p1::ui {
namespace {
const char* const kChrome[] = {"#1E3C58", "#0F2740", "#FFFFFF", "#B9C7D6", "#7FE3F0", "#1E4669"};
Colors makeColors(bool dark) {
    Colors c = dark ? Colors{
        "#0B1A2A", "#11263B", "#183249", "#1D3C57", "#1E4669",
        "#7CBBFF", "#A3D0FF", "#5CA6F2", "#08203A",
        "#EEF5FB", "#B4C4D3", "#9DB0C2", "#6F8397", "#2A435B", "#7E95AB", "#8FC6FF",
        "#9CCBFF", "#17395A", "#7FD9BC", "#143B35", "#F0C17B", "#43331F", "#FFAA9E", "#4A2526",
        "#12283E", "#2A435B", "#1972DD", "#0E52B4", {}, {}, {}, {}, {}, {}, "#E7523B"
    } : Colors{
        "#EAF0F6", "#F9FCFE", "#FFFFFF", "#E6EFF9", "#D9E8FB",
        "#1160CF", "#0F56BA", "#0C479C", "#FFFFFF",
        "#10253D", "#56687B", "#5F7185", "#92A1B0", "#D5DFE9", "#7A8B9D", "#1160CF",
        "#1259B8", "#E2EDFC", "#0B6E55", "#DDF3EC", "#875016", "#FFF0DA", "#B5301F", "#FCE8E5",
        "#F9FCFE", "#FFFFFF", "#1972DD", "#0E52B4", {}, {}, {}, {}, {}, {}, "#E7523B"
    };
    c.chromeFrom = kChrome[0]; c.chromeTo = kChrome[1]; c.chromeText = kChrome[2];
    c.chromeMuted = kChrome[3]; c.chromeAccent = kChrome[4]; c.chromeActive = kChrome[5];
    return c;
}
const Theme* currentTheme = nullptr;
}

const Colors& themeColors() {
    static const Colors fallback = makeColors(false);
    return currentTheme ? currentTheme->colors() : fallback;
}
bool themeIsDark() { return currentTheme && currentTheme->isDark(); }

Theme::Theme(QObject* parent) : QObject(parent), colors_(makeColors(false)) { registerUiResources();}
Theme::~Theme() { if (currentTheme == this) currentTheme = nullptr; }

void Theme::setDark(bool dark) {
    if (dark_ == dark) return;
    dark_ = dark;
    apply(*qApp);
    emit changed();
}

void Theme::apply(QApplication& app) {
    colors_ = makeColors(dark_);
    currentTheme = this;
    const auto& c = colors_;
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

    // 按钮、卡片、导航项由 Components 自绘；这里是其余标准控件。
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
        QLabel[role="eyebrow"] { color: @primary; font-size: 12px; font-weight: 700; }
        QFrame[flat="true"] { background: @raised; border: 1px solid @border; border-radius: 6px; }
        QLabel[badge] { border-radius: 4px; padding: 5px 10px; font-size: 12px; }
        QLabel[badge="info"] { color: @info; background: @infoBg; }
        QLabel[badge="warning"] { color: @warning; background: @warningBg; }
        QLabel[badge="error"] { color: @error; background: @errorBg; }
        QLabel[badge="success"] { color: @success; background: @successBg; }
        QLabel[tone="muted"] { color: @secondary; }
        QLabel[tone="brand"] { color: @primary; }
        QLabel[tone="chrome"] { color: @chromeText; }
        QLabel[tone="chromeMuted"] { color: @chromeMuted; }
        QLabel[tone="chromeAccent"] { color: @chromeAccent; }
        QLineEdit[bare="true"], QLineEdit[bare="true"]:focus { background: transparent; border: none; padding: 0; min-height: 30px; }
        QListWidget[bare="true"], QListWidget[bare="true"]:focus { background: transparent; border: none; padding: 0; }
        QPushButton { background: @raised; border: 1px solid @control; border-radius: 5px; padding: 0 18px; font-weight: 600; }
        QMessageBox QPushButton, QDialogButtonBox QPushButton { min-height: 38px; min-width: 64px; }
        QPushButton:hover { background: @hover; }
        QPushButton:pressed { background: @selected; }
        QPushButton:focus { border: 2px solid @focus; }
        QPushButton:disabled { color: @disabled; background: @surface; border-color: @border; }
        QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox { background: @raised; color: @text; border: 1px solid @control;
            border-radius: 5px; min-height: 40px; padding: 0 12px; selection-background-color: @primary; selection-color: @onPrimary; }
        QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus { border: 2px solid @focus; }
        QComboBox::drop-down { border: none; width: 26px; }
        QComboBox::down-arrow { image: url(@arrow); width: 12px; height: 12px; }
        QComboBox QAbstractItemView { background: @raised; color: @text; border: 1px solid @border; selection-background-color: @selected; selection-color: @text; }
        QProgressBar { border: none; border-radius: 3px; background: @selected; max-height: 6px; min-height: 6px; }
        QProgressBar::chunk { background: @primary; border-radius: 3px; }
        QListWidget { background: @raised; border: 1px solid @border; border-radius: 6px; padding: 4px; outline: 0; }
        QListWidget::item { min-height: 50px; padding: 0 12px; }
        QListWidget::item:hover { background: @hover; }
        QListWidget::item:selected { background: @selected; color: @text; }
        QListWidget:focus { border: 2px solid @focus; }
        QTabWidget::pane { border: 1px solid @border; border-radius: 6px; background: @raised; }
        QTabBar::tab { background: transparent; color: @secondary; padding: 10px 18px; font-weight: 600; border-bottom: 3px solid transparent; }
        QTabBar::tab:selected { color: @primary; border-bottom-color: @primary; }
        QScrollArea { border: none; background: transparent; }
        QScrollArea > QWidget > QWidget { background: transparent; }
        QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
        QScrollBar::handle:vertical { background: @control; border-radius: 5px; min-height: 32px; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QToolTip { background: @raised; color: @text; border: 1px solid @control; padding: 8px; }
        QMenu { background: @raised; color: @text; border: 1px solid @border; padding: 6px; }
        QMenu::item { padding: 9px 26px 9px 14px; border-radius: 4px; }
        QMenu::item:selected { background: @selected; }
        QMenu::item:disabled { color: @disabled; }
        QMenu::indicator { width: 14px; height: 14px; margin-left: 8px; }
        QMenu::separator { height: 1px; background: @border; margin: 4px 8px; }
        QDialog, QMessageBox { background: @canvas; }
        QCheckBox { spacing: 10px; min-height: 40px; border: 2px solid transparent; border-radius: 4px; }
        QCheckBox:focus { border-color: @focus; }
        QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid @control; border-radius: 3px; background: @raised; }
        QCheckBox::indicator:checked { background: @primary; border-color: @primary; image: url(@check); }
        QCheckBox::indicator:disabled { border-color: @border; background: @surface; }
        QCheckBox::indicator:checked:disabled { background: @disabled; border-color: @disabled; }
    )");
    const QList<QPair<QString, QString>> substitutions = {
        {"chromeAccent", c.chromeAccent}, {"chromeMuted", c.chromeMuted}, {"chromeText", c.chromeText},
        {"primaryPressed", c.primaryPressed}, {"primaryHover", c.primaryHover}, {"onPrimary", c.onPrimary},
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

QIcon Theme::icon(const QString& name) const { return lineIcon(name, QColor(colors_.primary), QColor(colors_.disabled)); }
}
