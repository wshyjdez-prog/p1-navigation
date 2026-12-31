#include "ui/common/NavBar.h"

#include "ui/common/Icons.h"
#include "ui/common/Theme.h"

#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>

namespace p1::ui {
namespace {
QFont sized(QFont font, int pixels, bool bold) { font.setPixelSize(pixels); font.setBold(bold); return font; }
constexpr int kIcon = 24, kIconGap = 11, kDisc = 40;

QColor faded(QColor color, double alpha) { color.setAlphaF(alpha); return color; }

constexpr double kLamp = .25;  // 灯的一半长度，占按钮宽度的比例

// 从底边的灯向上照的光：下窄上宽的梯形，越往上越淡，两侧柔和。
// 逐像素计算：用几层半透明渐变叠加会出现横向色带。
void paintBeam(QPainter& p, const QRectF& r, const QColor& light, double power) {
    const double ratio = p.device()->devicePixelRatioF();
    QImage image((r.size() * ratio).toSize(), QImage::Format_ARGB32_Premultiplied);
    const double w = image.width(), h = image.height();
    for (int y = 0; y < image.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(image.scanLine(y));
        const double up = 1 - (y + .5) / h;  // 0 在底边，1 在上边
        const double half = w * (kLamp + .21 * up), soft = w * (.03 + .05 * up), strength = power * (.6 * std::exp(-2.8 * up) + .03);
        for (int x = 0; x < image.width(); ++x) {
            const double away = std::abs(x + .5 - w / 2), side = std::clamp((half - away) / soft + .5, 0., 1.);
            const double alpha = strength * side * side * (3 - 2 * side) * (1 - .3 * away * away / (half * half));
            line[x] = qPremultiply(qRgba(light.red(), light.green(), light.blue(), qRound(255 * std::max(0., alpha))));
        }
    }
    p.drawImage(r, image);
}
// 底边的灯：一条亮线和它周围的光晕。
void paintLamp(QPainter& p, const QRectF& r, const QColor& light) {
    const double half = r.width() * kLamp, thick = std::min(3., r.height() / 16);
    const QPointF middle(r.center().x(), r.bottom());
    p.save();
    p.translate(middle);
    p.scale(1, .34);
    QRadialGradient halo(QPointF(0, 0), half * 1.25);
    halo.setColorAt(0, faded(light, .55));
    halo.setColorAt(1, faded(light, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(halo);
    p.drawEllipse(QPointF(0, 0), half * 1.25, half * 1.25);
    p.restore();
    QLinearGradient line(middle.x() - half, 0, middle.x() + half, 0);
    for (const auto& [at, alpha] : {std::pair{0., 0.}, {.18, 1.}, {.82, 1.}, {1., 0.}}) line.setColorAt(at, faded(light.lighter(112), alpha));
    p.fillRect(QRectF(middle.x() - half, r.bottom() - thick, 2 * half, thick), line);
}
}

void paintNavLight(QPainter& p, const QRectF& r, const QColor& light) {
    paintBeam(p, r, light, 1);
    paintLamp(p, r, light);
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
    const QColor light(c.chromeAccent);
    if (!disc_) {
        const QRectF r(rect());
        if (on) paintNavLight(p, r, light);
        else if (hover) paintBeam(p, r, light, .42);
        if (hasFocus()) {
            const double foot = r.width() * (.5 - kLamp) - 4;
            p.setPen(QPen(light, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolygon(QPolygonF({{r.left() + 8, r.top() + 5}, {r.right() - 8, r.top() + 5}, {r.right() - foot, r.bottom() - 6}, {r.left() + foot, r.bottom() - 6}}));
        }
    }
    QColor icon(on || accented_ ? c.chromeAccent : c.chromeMuted), words(on || accented_ || !detail_.isEmpty() ? c.chromeText : c.chromeMuted);
    if (!isEnabled()) { icon.setAlpha(110); words.setAlpha(110); }
    const auto title = sized(font(), 17, true), small = sized(font(), 15, false);
    const int padding = this->padding(), room = width() - 2 * padding - iconRoom() - kIconGap;
    const QString shown = QFontMetrics(title).elidedText(text(), Qt::ElideRight, room);
    const int w = QFontMetrics(title).horizontalAdvance(shown);
    double x = detail_.isEmpty() ? (width() - iconRoom() - kIconGap - w) / 2. : padding;
    const QPointF middle(x + iconRoom() / 2., height() / 2.);
    if (disc_) {
        // 圆底也从下方受光，与页面按钮同一个光源。
        QRadialGradient fill(middle + QPointF(0, kDisc * .5), kDisc);
        fill.setColorAt(0, faded(light, on ? .75 : hover ? .55 : .34));
        fill.setColorAt(1, faded(light, on ? .2 : .06));
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(c.chromeActive));
        p.drawEllipse(middle, kDisc / 2., kDisc / 2.);
        p.setPen(hasFocus() ? QPen(light, 2.5) : QPen(faded(light, .35), 1));
        p.setBrush(fill);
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
