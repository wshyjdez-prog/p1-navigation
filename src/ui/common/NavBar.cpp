#include "ui/common/NavBar.h"

#include "ui/common/Icons.h"
#include "ui/common/Panel.h"
#include "ui/common/Theme.h"

#include <QLinearGradient>
#include <QPainter>


namespace p1::ui {
namespace {
QFont sized(QFont font, int pixels, bool bold) { font.setPixelSize(pixels); font.setBold(bold); return font; }
constexpr int kIcon = 24, kIconGap = 11, kDisc = 40;
}

NavButton::NavButton(const QString& icon, const QString& text, QWidget* parent) : QPushButton(text, parent), iconName_(icon) {
    setAccessibleName(text);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
}
int NavButton::padding() const { return compact_ ? 14 : disc_ ? 20 : 27; }
int NavButton::iconRoom() const { return disc_ ? kDisc : kIcon; }
QSize NavButton::sizeHint() const {
    int width = iconRoom() + kIconGap + QFontMetrics(sized(font(), 17, true)).horizontalAdvance(text()) + 2 * padding();
    if (!detail_.isEmpty()) width += 10 + QFontMetrics(sized(font(), 15, false)).horizontalAdvance(detail_);
    return {width, NavBar::kHeight};
}
QSize NavButton::minimumSizeHint() const { return detail_.isEmpty() ? sizeHint() : QSize(120, NavBar::kHeight); }
void NavButton::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const bool on = isChecked(), hover = isEnabled() && underMouse();
    const QRectF pill = QRectF(rect()).adjusted(3, 14, -3, -14);
    if (on || hover) {
        QColor edge(c.chromeAccent);
        edge.setAlpha(170);
        p.setPen(on ? QPen(edge, 1.5) : QPen(Qt::NoPen));
        p.setBrush(on ? QColor(c.chromeActive) : QColor(255, 255, 255, 20));
        p.drawPath(shapePath(pill, kPill));
    }
    if (hasFocus()) { p.setPen(QPen(QColor(c.chromeAccent), 2.5)); p.setBrush(Qt::NoBrush); p.drawPath(shapePath(pill, kPill)); }
    QColor icon(on || accented_ ? c.chromeAccent : c.chromeMuted), words(on || accented_ || !detail_.isEmpty() ? c.chromeText : c.chromeMuted);
    if (!isEnabled()) { icon.setAlpha(110); words.setAlpha(110); }
    const auto title = sized(font(), 17, true), small = sized(font(), 15, false);
    const int padding = this->padding(), room = width() - 2 * padding - iconRoom() - kIconGap;
    const QString shown = QFontMetrics(title).elidedText(text(), Qt::ElideRight, room);
    const int w = QFontMetrics(title).horizontalAdvance(shown);
    double x = detail_.isEmpty() ? (width() - iconRoom() - kIconGap - w) / 2. : padding;
    const QPointF middle(x + iconRoom() / 2., height() / 2.);
    if (disc_) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.chromeActive));
        p.drawEllipse(middle, kDisc / 2., kDisc / 2.);
    }
    paintIcon(p, iconName_, QRectF(middle.x() - kIcon / 2., middle.y() - kIcon / 2., kIcon, kIcon), icon, 1.9);
    x += iconRoom() + kIconGap;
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
    place_->setDisc(true);
    place_->setDetail(QStringLiteral(" "));
    place_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    place_->setMaximumWidth(350);
    row_->addWidget(place_, 4);
    row_->addStretch(1);
    row_->addSpacing(18);
    assistant_->setObjectName("voiceAssistant");
    assistant_->setCheckable(true);
    assistant_->setAccented(true);
    assistant_->setDisc(true);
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
