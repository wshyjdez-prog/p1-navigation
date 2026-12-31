#include "ui/common/ThemePicker.h"

#include "ui/common/Icons.h"
#include "ui/common/NavBar.h"
#include "ui/common/Panel.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLinearGradient>
#include <QPainter>

namespace p1::ui {
ThemeSwatch::ThemeSwatch(const ThemeInfo& theme, QWidget* parent) : QPushButton(theme.name, parent), theme_(theme) {
    setObjectName("theme_" + theme.id);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setToolTip(theme.note);
    setAccessibleName(QStringLiteral("%1，%2主题").arg(theme.name, theme.dark ? QStringLiteral("深色") : QStringLiteral("浅色")));
    setAccessibleDescription(theme.note);
}
void ThemeSwatch::paintEvent(QPaintEvent*) {
    const auto &c = themeColors(), &t = theme_.colors;
    const bool on = isChecked();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    p.setPen(QPen(QColor(on ? c.primary : hasFocus() ? c.focus : c.border), on || hasFocus() ? 2 : 1));
    p.setBrush(QColor(on ? c.selected : underMouse() ? c.hover : c.raised));
    p.drawPath(shapePath(r, kBlock));

    // 小样用这套主题自己的颜色：搜索框、圆按钮、主按钮和底部导航条。
    constexpr double inset = 8;
    const QRectF view = r.adjusted(inset, inset, -inset, -42);
    const auto frame = shapePath(view, inside(kBlock, inset));
    p.save();
    p.setClipPath(frame);
    p.fillRect(view, QColor(t.canvas));
    p.setPen(QPen(QColor(t.border), 1));
    p.setBrush(QColor(t.raised));
    const QRectF search(view.left() + 9, view.top() + 9, view.width() * .56, 15);
    p.drawPath(shapePath(search, kPill));
    p.drawEllipse(QPointF(view.right() - 17, search.center().y()), 7.5, 7.5);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(t.primary));
    p.drawEllipse(QPointF(search.left() + 7.5, search.center().y()), 3.4, 3.4);
    const QRectF action(search.left(), search.bottom() + 8, view.width() * .42, 14);
    QLinearGradient fill(action.topLeft(), action.topRight());
    fill.setColorAt(0, QColor(t.actionFrom));
    fill.setColorAt(1, QColor(t.actionTo));
    p.setBrush(fill);
    p.drawPath(shapePath(action, {3}));
    const QRectF bar(view.left(), view.bottom() - 20, view.width(), 20);
    QLinearGradient chrome(bar.topLeft(), bar.topRight());
    chrome.setColorAt(0, QColor(t.chromeFrom));
    chrome.setColorAt(1, QColor(t.chromeTo));
    p.fillRect(bar, chrome);
    paintNavLight(p, QRectF(bar.center().x() - 17, bar.top(), 34, bar.height()), QColor(t.chromeAccent));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(t.chromeText));
    p.drawEllipse(bar.center(), 3, 3);
    p.setBrush(QColor(t.chromeMuted));
    for (const double x : {-30., 30.}) p.drawEllipse(QPointF(bar.center().x() + x, bar.center().y()), 3, 3);
    p.restore();
    p.setPen(QPen(QColor(c.border), 1));
    p.setBrush(Qt::NoBrush);
    p.drawPath(frame);

    const double y = view.bottom() + 21;
    QFont title = font();
    title.setPixelSize(15);
    title.setBold(true);
    p.setFont(title);
    p.setPen(QColor(c.text));
    p.drawText(QRectF(view.left() + 4, y - 12, view.width() - 30, 24), Qt::AlignLeft | Qt::AlignVCenter, theme_.name);
    const QPointF mark(view.right() - 11, y);
    if (on) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.primary));
        p.drawEllipse(mark, 10, 10);
        paintIcon(p, "check", QRectF(mark.x() - 7, mark.y() - 7, 14, 14), QColor(c.onPrimary), 3);
    } else paintIcon(p, theme_.dark ? "moon" : "sun", QRectF(mark.x() - 8, mark.y() - 8, 16, 16), QColor(c.secondary));
}

ThemePicker::ThemePicker(Theme& theme, QWidget* parent) : QWidget(parent) {
    setObjectName("themePicker");
    setAccessibleName(QStringLiteral("界面主题"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);
    auto* group = new QButtonGroup(this);
    for (const auto& info : themes()) {
        auto* swatch = new ThemeSwatch(info);
        group->addButton(swatch);
        row->addWidget(swatch, 1);
        connect(swatch, &QPushButton::toggled, &theme, [&theme, id = info.id](bool on) { if (on) theme.select(id); });
    }
    const auto sync = [this, &theme] { findChild<ThemeSwatch*>("theme_" + theme.current().id)->setChecked(true); };
    sync();
    connect(&theme, &Theme::changed, this, sync);
}
}  // namespace p1::ui
