#include "ui/common/Components.h"
#include "ui/common/Icons.h"
#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QScrollArea>
#include <QTimerEvent>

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
    result->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    return result;
}
QPushButton* button(const QString& text, bool primary, QWidget* parent) {
    auto* result = new CutButton(text, parent);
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

CutButton::CutButton(const QString& text, QWidget* parent) : QPushButton(text, parent) {
    setMinimumHeight(44);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
}
void CutButton::setBusy(bool busy) {
    if (busy == (timer_ != 0)) return;
    if (busy) { phase_ = 0; timer_ = startTimer(30); }
    else { killTimer(timer_); timer_ = 0; }
    setCursor(busy ? Qt::ArrowCursor : Qt::PointingHandCursor);
    update();
}
void CutButton::timerEvent(QTimerEvent* e) {
    if (e->timerId() != timer_) return QPushButton::timerEvent(e);
    phase_ = std::fmod(phase_ + .02, 1.);
    update();
}
void CutButton::changeEvent(QEvent* e) {
    QPushButton::changeEvent(e);
    if (e->type() == QEvent::EnabledChange) update();
}
QSize CutButton::sizeHint() const {
    QFont f = font();
    f.setBold(true);
    const QFontMetrics fm(f);
    const bool picture = !iconName_.isEmpty() || !icon().isNull();
    const int width = fm.horizontalAdvance(text()) + (picture ? 20 + (text().isEmpty() ? 0 : 10) : 0) + (menu() ? 18 : 0);
    return {width + (variant() == "link" ? 16 : 40), std::max(minimumHeight(), 44)};
}
void CutButton::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    const QString kind = variant();
    const bool primary = kind == "primary", danger = kind == "danger", link = kind == "link", chrome = kind == "chrome";
    const bool on = isEnabled(), hover = on && underMouse(), down = isDown() || (isCheckable() && isChecked());
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    const auto path = cutPath(r, 10, 10, 3);
    QColor ink(c.text);
    if (timer_) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.selected));
        p.drawPath(path);
        ink = QColor(c.primary);
        // 往返移动的一段进度。
        const double span = r.width() * .28, x = r.left() + 10 + (r.width() - 20 - span) * (1 - std::cos(phase_ * 2 * std::acos(-1.))) / 2;
        p.setBrush(ink);
        p.drawRoundedRect(QRectF(x, r.bottom() - 6, span, 2.5), 1.2, 1.2);
    } else if (primary) {
        ink = Qt::white;
        if (on) {
            QLinearGradient fill(r.topLeft(), r.topRight());
            QColor from(c.actionFrom), to(c.actionTo);
            if (down) { from = from.darker(118); to = to.darker(118); }
            else if (hover) { from = from.lighter(108); to = to.lighter(108); }
            fill.setColorAt(0, from);
            fill.setColorAt(1, to);
            p.setBrush(fill);
        } else {
            p.setBrush(QColor(c.border));
            ink = QColor(c.disabled);
        }
        p.setPen(Qt::NoPen);
        p.drawPath(path);
    } else if (chrome) {
        ink = QColor(on ? c.chromeText : c.chromeMuted);
        p.setPen(QPen(QColor(255, 255, 255, 90), 1));
        p.setBrush(QColor(127, 227, 240, down ? 70 : hover ? 56 : 34));
        p.drawPath(path);
    } else if (link || danger) {
        ink = on ? QColor(danger ? c.error : c.primary) : QColor(c.disabled);
        if (hover || down) { p.setPen(Qt::NoPen); p.setBrush(QColor(danger ? c.errorBg : c.hover)); p.drawPath(path); }
    } else {
        ink = QColor(on ? c.text : c.disabled);
        p.setPen(QPen(QColor(on ? c.control : c.border), 1));
        p.setBrush(QColor(!on ? c.surface : down ? c.selected : hover ? c.hover : c.raised));
        p.drawPath(path);
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(primary && on ? QColor(255, 255, 255, 220) : QColor(chrome ? c.chromeAccent : c.focus), 2));
        p.drawPath(cutPath(r.adjusted(primary ? 3 : 0, primary ? 3 : 0, primary ? -3 : 0, primary ? -3 : 0), 9, 9, 3));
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
        const QRectF at(x, height() / 2. - 10, 20, 20);
        if (!iconName_.isEmpty()) paintIcon(p, iconName_, at, ink, 2);
        else icon().paint(&p, at.toRect(), Qt::AlignCenter, on ? QIcon::Normal : QIcon::Disabled);
        x += 20 + gap;
    }
    p.setPen(ink);
    p.drawText(QRectF(x, 0, width(), height() - (timer_ ? 4 : 0)), Qt::AlignLeft | Qt::AlignVCenter, shown);
    if (arrow) paintIcon(p, "chevron", QRectF(width() - 28, height() / 2. - 7, 14, 14), ink, 2.4);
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
    QColor ink = ink_.isValid() ? ink_ : QColor(chrome ? (accented_ ? c.chromeAccent : c.chromeMuted) : (accented_ ? c.primary : c.text));
    if (!isEnabled()) ink.setAlpha(100);
    if (filled_) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.actionFrom));
        p.drawPath(cutPath(r, 8, 8, 3));
        ink = Qt::white;
    } else if (hover) {
        p.setPen(Qt::NoPen);
        p.setBrush(chrome ? QColor(255, 255, 255, isDown() ? 46 : 26) : QColor(isDown() ? c.selected : c.hover));
        p.drawPath(cutPath(r, 8, 8, 3));
    }
    if (hasFocus()) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(chrome ? c.chromeAccent : c.focus), 2));
        p.drawPath(cutPath(r, 8, 8, 3));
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
    if (chosen || hover) {
        p->fillRect(r, QColor(chosen ? c.selected : c.hover));
        p->fillRect(QRect(r.left(), r.top(), 3, r.height()), QColor(c.primary));
    } else if (index.row() + 1 < index.model()->rowCount()) {
        p->setPen(QColor(c.border));
        p->drawLine(r.left() + 56, r.bottom(), r.right() - 14, r.bottom());
    }
    const QString icon = index.data(kIconRole).toString(), meta = index.data(kMetaRole).toString();
    int left = r.left() + 16;
    if (!icon.isEmpty()) {
        paintIcon(*p, icon, QRectF(left + 2, r.center().y() - 11, 22, 22), QColor(on ? c.primary : c.disabled));
        left += 40;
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
        p->drawRect(QRectF(r).adjusted(1, 1, -1, -1));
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
    p.drawPath(cutPath(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 18, 18, 5));
}
}
