#include "ui/common/Components.h"
#include "ui/common/Icons.h"
#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QLinearGradient>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QTimerEvent>
#include <QWindow>

#include <cmath>

namespace p1::ui {
QLabel* label(const QString& text, const char* role, QWidget* parent) {
    auto* result = new QLabel(text, parent);
    result->setProperty("role", role);
    result->setWordWrap(true);
    result->setTextFormat(Qt::PlainText);
    result->setMinimumWidth(0);
    return result;
}
QLabel* badge(const QString& text, const char* tone, QWidget* parent) {
    auto* result = label(text, "caption", parent);
    result->setProperty("badge", tone);
    result->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Maximum);
    return result;
}
QPushButton* button(const QString& text, bool primary, QWidget* parent) {
    auto* result = new ActionButton(text, parent);
    if (primary) result->setProperty("variant", "primary");
    return result;
}
QWidget* scrollable(QWidget* content) {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(content);
    return scroll;
}

namespace {
// 只建立这个控件自己的窗口。不能用 winId()：它会把同一父控件下的其他控件（包括地图）也变成原生窗口，
// 地图里的 OpenGL 图层随后变黑或停住。
struct WindowMaker : QWidget {
    static void make(QWidget* widget) { (widget->*&WindowMaker::create)(0, true, true); }
};

void roundMenu(QMenu* menu) {
    menu->setAttribute(Qt::WA_TranslucentBackground);
    // Wayland 要求子菜单的窗口挂在上一级菜单上。同一个菜单有时是子菜单、有时单独弹出，所以每次弹出前再定。
    QObject::connect(menu, &QMenu::aboutToShow, menu, [menu] {
        const auto* above = QApplication::activePopupWidget();
        if (!above || above == menu) above = menu->parentWidget() ? menu->parentWidget()->window() : nullptr;
        if (!above) return;
        WindowMaker::make(menu);  // 先建窗口才有 windowHandle()
        menu->windowHandle()->setTransientParent(above->windowHandle());
    });
}

struct Unpainted : QObject {
    using QObject::QObject;
    bool eventFilter(QObject*, QEvent* e) override { return e->type() == QEvent::Paint; }
};

void roundCombo(QComboBox* box) {
    box->setItemDelegate(new QStyledItemDelegate(box));  // 默认的画法不理会样式表里一行的圆角
    auto* popup = box->view()->window();
    // 外框会铺一层方形底色，不让它画。样式表的 combobox-popup: 0 也能去掉底色，但不能用：
    // 列表靠近屏幕底部时会被桌面推到鼠标下面，松开鼠标就误选一项。
    popup->installEventFilter(new Unpainted(popup));
    popup->setWindowFlags(popup->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    popup->setAttribute(Qt::WA_TranslucentBackground);
}

// 控件第一次显示之前会收到一次 Polish，这时窗口还没有建立。
struct PopupStyler : QObject {
    using QObject::QObject;
    bool eventFilter(QObject* object, QEvent* e) override {
        if (e->type() != QEvent::Polish) return false;
        if (auto* menu = qobject_cast<QMenu*>(object)) roundMenu(menu);
        else if (auto* box = qobject_cast<QComboBox*>(object)) roundCombo(box);
        else if (object->inherits("QTipLabel")) static_cast<QWidget*>(object)->setAttribute(Qt::WA_TranslucentBackground);
        return false;
    }
};
}

void stylePopups(QApplication& app) {
    const QString name = QStringLiteral("popupStyler");
    if (app.findChild<QObject*>(name, Qt::FindDirectChildrenOnly)) return;
    auto* styler = new PopupStyler(&app);
    styler->setObjectName(name);
    app.installEventFilter(styler);
}

namespace {
QColor blend(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t, a.blueF() + (b.blueF() - a.blueF()) * t);
}
QColor faded(QColor color, double alpha) { color.setAlphaF(alpha); return color; }
QLinearGradient gradient(QPointF from, QPointF to, const QColor& a, const QColor& b) {
    QLinearGradient fill(from, to);
    fill.setColorAt(0, a);
    fill.setColorAt(1, b);
    return fill;
}
}

ActionButton::ActionButton(const QString& text, QWidget* parent) : QPushButton(text, parent) {
    setMinimumHeight(44);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
}
void ActionButton::setBusy(bool busy) {
    if (busy == (timer_ != 0)) return;
    if (busy) { phase_ = 0; timer_ = startTimer(30); }
    else { killTimer(timer_); timer_ = 0; }
    setCursor(busy ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}
void ActionButton::timerEvent(QTimerEvent* e) {
    if (e->timerId() != timer_) return QPushButton::timerEvent(e);
    phase_ = std::fmod(phase_ + .02, 1.);
    update();
}
void ActionButton::changeEvent(QEvent* e) {
    QPushButton::changeEvent(e);
    if (e->type() == QEvent::EnabledChange) update();
}
QSize ActionButton::sizeHint() const {
    QFont f = font();
    f.setBold(true);
    const QFontMetrics fm(f);
    const bool picture = !iconName_.isEmpty() || !icon().isNull();
    const int width = fm.horizontalAdvance(text()) + (picture ? 20 + (text().isEmpty() ? 0 : 10) : 0) + (menu() ? 18 : 0);
    return {width + (variant() == "link" ? 24 : 44), std::max(minimumHeight(), 44)};
}
void ActionButton::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    const QString kind = variant();
    const bool primary = kind == "primary", danger = kind == "danger", link = kind == "link", chrome = kind == "chrome";
    const bool on = isEnabled(), hover = on && underMouse(), down = isDown() || (isCheckable() && isChecked());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // 下方留出投影的位置；按下时投影消失，按钮下移 1。
    const QRectF r = QRectF(rect()).adjusted(2, down ? 2 : 1, -2, down ? -3 : -4);
    const auto path = shapePath(r, kButton);
    // 投影向下扩散，颜色随按钮；rim 是上缘的亮边。
    const auto shadow = [&](const QColor& color, double strength) {
        p.setPen(Qt::NoPen);
        for (int i = 3; i > 0; --i) { p.setBrush(faded(color, strength / 3)); p.drawPath(shapePath(r.adjusted(.9 - i * .3, 2, i * .3 - .9, i), kButton)); }
    };
    const auto rim = [&](double strength) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QBrush(gradient(r.topLeft(), QPointF(r.left(), r.center().y()), faded(Qt::white, strength), faded(Qt::white, 0))), 1.2));
        p.drawPath(shapePath(r.adjusted(.8, .8, -.8, -.8), inside(kButton, .8, 0)));
    };
    QColor ink(c.text), iconInk;
    if (timer_) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.selected));
        p.drawPath(path);
        ink = QColor(c.primary);
        // 往返移动的一段进度。
        const double span = r.width() * .28, x = r.left() + 20 + (r.width() - 40 - span) * (1 - std::cos(phase_ * 2 * std::acos(-1.))) / 2;
        p.setBrush(ink);
        p.drawRoundedRect(QRectF(x, r.bottom() - 6, span, 2.5), 1.2, 1.2);
    } else if (primary) {
        ink = QColor(c.onAction);
        if (on) {
            QColor from(c.actionFrom), to(c.actionTo);
            if (down) { from = from.darker(118); to = to.darker(118); }
            else if (hover) { from = from.lighter(108); to = to.lighter(108); }
            if (!down) shadow(to, hover ? .6 : .42);
            p.setBrush(gradient(r.topLeft(), r.bottomRight(), from, to));
        } else {
            p.setBrush(QColor(c.border));
            ink = QColor(c.disabled);
        }
        p.setPen(Qt::NoPen);
        p.drawPath(path);
        if (on && !down) rim(.55);
    } else if (chrome) {
        ink = QColor(on ? c.chromeText : c.chromeMuted);
        const QColor light(c.chromeAccent);
        const double more = down ? .16 : hover ? .1 : 0;
        p.setPen(QPen(faded(light, .55), 1));
        p.setBrush(gradient(r.topLeft(), r.bottomLeft(), faded(light, .1 + more), faded(light, .3 + more)));  // 与导航条一样从下方受光
        p.drawPath(path);
    } else if (link) {
        ink = QColor(on ? c.primary : c.disabled);
        if (hover || down) { p.setPen(Qt::NoPen); p.setBrush(QColor(c.hover)); p.drawPath(path); }
    } else if (!on) {
        ink = QColor(c.disabled);
        p.setPen(QPen(QColor(c.border), 1));
        p.setBrush(QColor(c.surface));
        p.drawPath(path);
    } else {
        // 普通按钮由底色渐变到一点主色，危险操作渐变到淡红。
        const QColor tint(danger ? c.error : c.primary), base(danger ? c.errorBg : c.raised);
        ink = QColor(danger ? c.error : c.text);
        iconInk = tint;
        if (!down) shadow(blend(tint, QColor(12, 34, 58), .5), hover ? .26 : .16);
        const QColor from = danger ? blend(base, QColor(c.raised), .75) : base, to = danger ? base : blend(base, tint, .1);
        p.setPen(QPen(danger ? faded(tint, hover || down ? .9 : .5) : hover || down ? tint : QColor(c.control), 1));
        p.setBrush(gradient(r.topLeft(), r.bottomLeft(), down ? to : hover ? blend(from, to, .5) : from, to));
        p.drawPath(path);
    }
    if (!iconInk.isValid()) iconInk = ink;
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(primary && on ? c.onAction : chrome ? c.chromeAccent : c.focus), 2));
        const double in = primary ? 3 : 0;
        p.drawPath(shapePath(r.adjusted(in, in, -in, -in), inside(kButton, in, 0)));
    }
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    const QFontMetrics fm(f);
    const bool picture = (!iconName_.isEmpty() || !icon().isNull()) && !timer_;
    const int gap = text().isEmpty() ? 0 : 10, arrow = menu() ? 18 : 0;
    const int available = width() - (link ? 12 : 24) - (picture ? 20 + gap : 0) - arrow;
    const QString shown = fm.elidedText(text(), Qt::ElideRight, std::max(0, available));
    double x = (width() - fm.horizontalAdvance(shown) - (picture ? 20 + gap : 0) - arrow) / 2.;
    if (picture) {
        const QRectF at(x, r.center().y() - 10, 20, 20);
        if (!iconName_.isEmpty()) paintIcon(p, iconName_, at, iconInk, 2);
        else icon().paint(&p, at.toRect(), Qt::AlignCenter, on ? QIcon::Normal : QIcon::Disabled);
        x += 20 + gap;
    }
    p.setPen(ink);
    p.drawText(QRectF(x, r.top(), width(), r.height() - (timer_ ? 4 : 0)), Qt::AlignLeft | Qt::AlignVCenter, shown);
    if (arrow) paintIcon(p, "chevron", QRectF(width() - 28, r.center().y() - 7, 14, 14), ink, 2.4);
}

IconButton::IconButton(const QString& icon, const QString& name, Tone tone, QWidget* parent)
    : QPushButton(parent), iconName_(icon), tone_(tone) {
    setAccessibleName(name);
    setToolTip(name);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::TabFocus);
}
QSize IconButton::sizeHint() const {
    QFont f = font();
    f.setBold(true);
    const int words = text().isEmpty() ? 0 : QFontMetrics(f).horizontalAdvance(text()) + (iconName_.isEmpty() ? 0 : 8);
    return {std::max(44, words + (iconName_.isEmpty() ? 0 : pixels_) + 20), 44};
}
void IconButton::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    const bool chrome = tone_ == Tone::Chrome, hover = isEnabled() && (underMouse() || isDown());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(2, 2, -2, -2);
    QColor ink(chrome ? (accented_ ? c.chromeAccent : c.chromeMuted) : (accented_ ? c.primary : c.text));
    if (!isEnabled()) ink.setAlpha(100);
    if (filled_) {
        p.setPen(Qt::NoPen);
        p.setBrush(gradient(r.topLeft(), r.bottomRight(), QColor(c.actionFrom), QColor(c.actionTo)));
        p.drawPath(shapePath(r, kPill));
        ink = QColor(c.onAction);
    } else if (hover) {
        p.setPen(Qt::NoPen);
        p.setBrush(chrome ? QColor(255, 255, 255, isDown() ? 46 : 26) : QColor(isDown() ? c.selected : c.hover));
        p.drawPath(shapePath(r, kPill));
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(chrome ? c.chromeAccent : c.focus), 2));
        p.drawPath(shapePath(r, kPill));
    }
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    const int words = text().isEmpty() ? 0 : QFontMetrics(f).horizontalAdvance(text()), picture = iconName_.isEmpty() ? 0 : pixels_;
    const int gap = words && picture ? 8 : 0;
    double x = (width() - words - picture - gap) / 2.;
    if (picture) { paintIcon(p, iconName_, QRectF(x, (height() - pixels_) / 2., pixels_, pixels_), ink, 2); x += picture + gap; }
    p.setPen(filled_ || !chrome || accented_ ? ink : QColor(c.chromeText));
    if (words) p.drawText(QRectF(x, 0, words + 4, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
}

QSize RowDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto lines = index.data(Qt::DisplayRole).toString().count('\n');
    Q_UNUSED(option);
    // 宽度交给列表：固定宽度会在列表变窄后留下横向滚动条。
    return {0, std::max({48 + 20 * int(lines), 68, index.data(Qt::SizeHintRole).toSize().height()})};
}
void RowDelegate::paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const {
    const auto& c = themeColors();
    const bool on = option.state & QStyle::State_Enabled, chosen = option.state & QStyle::State_Selected, hover = option.state & QStyle::State_MouseOver;
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    const QRect r = option.rect;
    // 底色与外面一层同心：列表框，或没有框的列表所在的面板。两者都离这一行 7，底色再缩进 2。
    const Shape tile = inside(option.widget && option.widget->property("bare").toBool() ? kSheet : kBlock, 9);
    if (chosen || hover) {
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(chosen ? c.selected : c.hover));
        p->drawPath(shapePath(QRectF(r).adjusted(2, 2, -2, -2), tile));
        // 选中除了底色，左侧还有一根短条。
        if (chosen) { p->setBrush(QColor(c.primary)); p->drawRoundedRect(QRectF(r.left() + 6, r.center().y() - 11, 4, 23), 2, 2); }
    } else if (index.row() + 1 < index.model()->rowCount()) {
        p->setPen(QColor(c.border));
        p->drawLine(r.left() + 66, r.bottom(), r.right() - 14, r.bottom());
    }
    const QString icon = index.data(kIconRole).toString(), meta = index.data(kMetaRole).toString();
    int left = r.left() + 16;
    if (!icon.isEmpty()) {
        const QPointF middle(left + 19, r.center().y() + .5);
        p->setPen(Qt::NoPen);
        p->setBrush(QColor(chosen ? c.raised : c.selected));
        p->drawEllipse(middle, 19, 19);
        paintIcon(*p, icon, QRectF(middle.x() - 10, middle.y() - 10, 20, 20), QColor(on ? c.primary : c.disabled));
        left += 50;
    }
    int right = r.right() - 14;
    QFont small = option.font;
    small.setPixelSize(13);
    if (!meta.isEmpty()) {
        const int w = QFontMetrics(small).horizontalAdvance(meta);
        p->setFont(small);
        p->setPen(QColor(c.secondary));
        p->drawText(QRect(right - w, r.top(), w, r.height()), Qt::AlignRight | Qt::AlignVCenter, meta);
        right -= w + 12;
    }
    const QString text = index.data(Qt::DisplayRole).toString();
    const QStringList lines = text.split('\n');
    QFont title = option.font;
    title.setPixelSize(15);
    title.setBold(true);
    const QFontMetrics tm(title), sm(small);
    const int total = tm.height() + int(lines.size() - 1) * (sm.height() + 1) + (lines.size() > 1 ? 2 : 0);
    int y = r.center().y() - total / 2;
    p->setFont(title);
    p->setPen(QColor(on ? c.text : c.disabled));
    p->drawText(QRect(left, y, right - left, tm.height()), Qt::AlignLeft | Qt::AlignVCenter, tm.elidedText(lines.front(), Qt::ElideRight, right - left));
    y += tm.height() + 2;
    p->setFont(small);
    p->setPen(QColor(on ? c.secondary : c.disabled));
    for (int i = 1; i < lines.size(); ++i, y += sm.height() + 1)
        p->drawText(QRect(left, y, right - left, sm.height()), Qt::AlignLeft | Qt::AlignVCenter, sm.elidedText(lines[i], Qt::ElideRight, right - left));
    if (option.state & QStyle::State_HasFocus && chosen) {
        p->setBrush(Qt::NoBrush);
        p->setPen(QPen(QColor(c.focus), 1.5));
        p->drawPath(shapePath(QRectF(r).adjusted(2, 2, -2, -2), tile));
    }
    p->restore();
}

Card::Card(Theme& theme, QWidget* parent) : QFrame(parent), body_(new QVBoxLayout(this)) {
    setProperty("card", true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    body_->setContentsMargins(24, 22, 24, 22);
    body_->setSpacing(14);
    QObject::connect(&theme, &Theme::changed, this, qOverload<>(&QWidget::update));
}
void Card::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor(c.surface));
    p.setPen(QPen(QColor(c.border), 1));
    p.drawPath(shapePath(QRectF(rect()).adjusted(.5, .5, -.5, -.5), kSheet));
}
}
