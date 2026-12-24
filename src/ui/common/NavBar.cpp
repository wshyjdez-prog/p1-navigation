#include "ui/common/NavBar.h"

#include "ui/common/Icons.h"
#include "ui/common/Theme.h"

#include <QLinearGradient>
#include <QPainter>

#include <algorithm>

namespace p1::ui {
namespace {
QFont sized(QFont font, int pixels, bool bold) { font.setPixelSize(pixels); font.setBold(bold); return font; }
constexpr int kIcon = 24, kIconGap = 11;
}

NavButton::NavButton(const QString& icon, const QString& text, QWidget* parent) : QPushButton(text, parent), iconName_(icon) {
    setAccessibleName(text);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
}
QSize NavButton::sizeHint() const {
    int width = kIcon + kIconGap + QFontMetrics(sized(font(), 17, true)).horizontalAdvance(text()) + 2 * (compact_ ? 14 : 27);
    if (!detail_.isEmpty()) width += 10 + QFontMetrics(sized(font(), 15, false)).horizontalAdvance(detail_);
    return {width, NavBar::kHeight};
}
QSize NavButton::minimumSizeHint() const { return detail_.isEmpty() ? sizeHint() : QSize(120, NavBar::kHeight); }
void NavButton::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool on = isChecked(), hover = isEnabled() && underMouse();
    if (on) {
        QLinearGradient fill(0, 0, 0, height());
        fill.setColorAt(0, QColor(c.chromeActive));
        QColor low(c.chromeActive);
        low.setAlpha(70);
        fill.setColorAt(1, low);
        p.fillRect(rect(), fill);
        p.fillRect(QRectF(12, 0, width() - 24, 3), QColor(c.chromeAccent));
    } else if (hover) p.fillRect(rect(), QColor(255, 255, 255, 16));
    if (hasFocus()) { p.setPen(QPen(QColor(c.chromeAccent), 1.5)); p.setBrush(Qt::NoBrush); p.drawRect(QRectF(rect()).adjusted(4, 6, -4, -6)); }
    QColor icon(on || accented_ ? c.chromeAccent : c.chromeMuted), words(on || accented_ || !detail_.isEmpty() ? c.chromeText : c.chromeMuted);
    if (!isEnabled()) { icon.setAlpha(110); words.setAlpha(110); }
    const auto title = sized(font(), 17, true), small = sized(font(), 15, false);
    const int padding = compact_ ? 14 : 27, room = width() - 2 * padding - kIcon - kIconGap;
    const QString shown = QFontMetrics(title).elidedText(text(), Qt::ElideRight, room);
    const int w = QFontMetrics(title).horizontalAdvance(shown);
    double x = detail_.isEmpty() ? (width() - kIcon - kIconGap - w) / 2. : padding + 5;
    paintIcon(p, iconName_, QRectF(x, height() / 2. - kIcon / 2., kIcon, kIcon), icon, 1.9);
    x += kIcon + kIconGap;
    p.setFont(title);
    p.setPen(words);
    p.drawText(QRectF(x, 0, w + 4, height()), Qt::AlignLeft | Qt::AlignVCenter, shown);
    if (detail_.isEmpty() || room - w < 40) return;
    p.setFont(small);
    p.setPen(QColor(c.chromeMuted));
    p.drawText(QRectF(x + w + 12, 0, room - w - 12, height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetrics(small).elidedText(detail_, Qt::ElideRight, room - w - 12));
}

NavBar::NavBar(QWidget* parent) : QWidget(parent), row_(new QHBoxLayout(this)), place_(new NavButton("pin", {})), assistant_(new NavButton("mic", QStringLiteral("语音助手"))) {
    setObjectName("navigationBar");
    setFixedHeight(kHeight);
    row_->setContentsMargins(0, 0, 14, 0);
    row_->setSpacing(0);
    place_->setObjectName("currentMap");
    place_->setDetail(QStringLiteral(" "));
    place_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    place_->setMaximumWidth(330);
    row_->addWidget(place_, 3);
    row_->addStretch(2);
    row_->addSpacing(18);
    assistant_->setObjectName("voiceAssistant");
    assistant_->setCheckable(true);
    assistant_->setAccented(true);
    row_->addWidget(assistant_);
}
void NavBar::add(NavButton* button) {
    row_->insertWidget(1 + int(pages_.size()), button);
    pages_.append(button);
}
void NavBar::setCompact(bool on) { row_->setSpacing(on ? 0 : 22); for (auto* b : pages_) b->setCompact(on); assistant_->setCompact(on); place_->setCompact(on); }
void NavBar::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    QLinearGradient fill(0, 0, width(), 0);
    fill.setColorAt(0, QColor(c.chromeFrom).darker(112));
    fill.setColorAt(.5, QColor(c.chromeTo).lighter(108));
    fill.setColorAt(1, QColor(c.chromeTo));
    p.fillRect(rect(), fill);
    p.fillRect(QRect(0, 0, width(), 1), QColor(255, 255, 255, 36));
    if (!assistant_->isHidden()) p.fillRect(QRect(assistant_->x() - 1, 24, 1, height() - 48), QColor(255, 255, 255, 50));
}
}
