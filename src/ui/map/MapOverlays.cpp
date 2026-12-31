#include "ui/map/MapOverlays.h"

#include "ui/common/Icons.h"
#include "ui/common/Theme.h"

#include <QComboBox>
#include <QEvent>
#include <QHash>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QTime>

#include <algorithm>
#include <cmath>
#include <functional>

namespace p1::ui {
using contracts::GuidanceKind;
namespace {
constexpr int S = kPanelShadow;

QFont sized(QFont font, int pixels, bool bold) {
    font.setPixelSize(pixels);
    font.setBold(bold);
    return font;
}
// 画一段文字并返回其宽度；y 为文字框中线。
double put(QPainter& p, double x, double middle, const QString& text, int pixels, bool bold, const QColor& ink) {
    p.setFont(sized(p.font(), pixels, bold));
    p.setPen(ink);
    const double w = QFontMetricsF(p.font()).horizontalAdvance(text);
    p.drawText(QRectF(x, middle - pixels, w + 2, pixels * 2), Qt::AlignLeft | Qt::AlignVCenter, text);
    return w;
}
QWidget* rule(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFixedHeight(1);
    line->setStyleSheet("background:rgba(120,140,160,60);border:none;");
    return line;
}
// 图标下面的圆形底色。
void disc(QPainter& p, QPointF centre, double radius, const QColor& fill) {
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawEllipse(centre, radius, radius);
}
QLinearGradient actionFill(const QRectF& r) {
    QLinearGradient fill(r.topLeft(), r.bottomRight());
    fill.setColorAt(0, QColor(themeColors().actionFrom));
    fill.setColorAt(1, QColor(themeColors().actionTo));
    return fill;
}
// 标签在宽度内省略，完整文字放在提示里。
class ElidedLabel final : public QLabel {
public:
    using QLabel::QLabel;
    QSize minimumSizeHint() const override { return {0, QLabel::minimumSizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setFont(font());
        p.setPen(palette().color(QPalette::WindowText));
        const QString shown = fontMetrics().elidedText(text(), Qt::ElideRight, width());
        p.drawText(rect(), int(alignment() | Qt::AlignVCenter), shown);
    }
};
QLabel* elided(int pixels, bool bold, const char* tone = "") {
    auto* label = new ElidedLabel;
    label->setTextFormat(Qt::PlainText);
    label->setFont(sized(label->font(), pixels, bold));
    label->setProperty("tone", tone);
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return label;
}
void setElided(QLabel* label, const QString& text) {
    if (label->text() == text) return;
    label->setText(text);
    label->setToolTip(text);
}

struct Arrow { QPainterPath path; QPointF tip; double heading; };
// 24×24 网格里的转向箭头，heading 为箭头朝向（顺时针，0 向上）。
Arrow arrowTo(int degrees) {
    Arrow a;
    const int size = std::abs(degrees);
    if (size == 0) { a.path.moveTo(12, 21); a.path.lineTo(12, 3.6); a.tip = {12, 3.6}; a.heading = 0; return a; }
    if (size == 45) { a.path.moveTo(8, 21); a.path.lineTo(8, 14.5); a.path.quadTo(8, 12, 9.8, 10.2); a.path.lineTo(16.6, 3.8); a.tip = {16.6, 3.8}; a.heading = 45; }
    else if (size == 90) { a.path.moveTo(6.5, 21); a.path.lineTo(6.5, 12.5); a.path.quadTo(6.5, 8.6, 10.4, 8.6); a.path.lineTo(19.8, 8.6); a.tip = {19.8, 8.6}; a.heading = 90; }
    else if (size == 135) { a.path.moveTo(6.5, 21); a.path.lineTo(6.5, 6.4); a.path.quadTo(6.5, 3.4, 9, 5.4); a.path.lineTo(17.6, 14.4); a.tip = {17.6, 14.4}; a.heading = 135; }
    else { a.path.moveTo(7, 21); a.path.lineTo(7, 9); a.path.arcTo(QRectF(7, 4, 10, 10), 180, -180); a.path.lineTo(17, 17.4); a.tip = {17, 17.4}; a.heading = 180; }
    if (degrees < 0) {
        const QTransform mirror(-1, 0, 0, 1, 24, 0);
        a.path = mirror.map(a.path);
        a.tip = mirror.map(a.tip);
        a.heading = -a.heading;
    }
    return a;
}
void drawArrow(QPainter& p, const Arrow& a, double head) {
    p.drawPath(a.path);
    QPolygonF wings;
    for (double side : {-140., 0., 140.}) {
        if (side == 0) { wings.append(a.tip); continue; }
        const double r = (a.heading + side) * std::acos(-1.) / 180;
        wings.append(a.tip + QPointF(std::sin(r), -std::cos(r)) * head);
    }
    p.drawPolyline(wings);
}
void onGrid(QPainter& p, const QRectF& rect, const QColor& ink, double stroke, const std::function<void()>& draw) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(rect.topLeft());
    p.scale(rect.width() / 24., rect.height() / 24.);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    draw();
    p.restore();
}
int degreesOf(GuidanceKind kind) {
    switch (kind) {
    case GuidanceKind::TurnLeft: return -90;
    case GuidanceKind::TurnRight: return 90;
    case GuidanceKind::SlightLeft: case GuidanceKind::KeepLeft: return -45;
    case GuidanceKind::SlightRight: case GuidanceKind::KeepRight: return 45;
    case GuidanceKind::SharpLeft: return -135;
    case GuidanceKind::SharpRight: return 135;
    case GuidanceKind::UTurn: return -180;
    default: return 0;
    }
}
}  // namespace

QString distanceText(double m) {
    return m >= 1000 ? QStringLiteral("%1 km").arg(m / 1000, 0, 'f', m >= 100000 ? 0 : 1) : QStringLiteral("%1 m").arg(std::max(0., m), 0, 'f', 0);
}
QString minutesText(double seconds) {
    const int minutes = std::max(1, int(std::lround(seconds / 60)));
    return minutes < 60 ? QStringLiteral("%1 分钟").arg(minutes) : QStringLiteral("%1 小时 %2 分").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0'));
}
QLabel* overlayText(const QString& text, int pixels, bool bold, const char* tone, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setFont(sized(label->font(), pixels, bold));
    label->setProperty("tone", tone);
    return label;
}

void paintTurn(QPainter& p, GuidanceKind kind, const QRectF& rect, const QColor& ink, double stroke) {
    if (kind == GuidanceKind::ArriveDestination) return paintIcon(p, "flag", rect, ink, stroke * .8);
    onGrid(p, rect, ink, stroke, [&] { drawArrow(p, arrowTo(degreesOf(kind)), 6.6); });
}
void paintLane(QPainter& p, const QString& directions, const QRectF& rect, const QColor& ink, double stroke) {
    static const QHash<QString, int> known{{"left", -90}, {"right", 90}, {"slight_left", -45}, {"slight_right", 45}, {"merge_to_left", -45},
        {"merge_to_right", 45}, {"sharp_left", -135}, {"sharp_right", 135}, {"reverse", -180}, {"through", 0}, {"none", 0}, {"", 0}};
    QVector<int> turns;
    for (const auto& name : directions.split(';')) if (const auto it = known.constFind(name.trimmed()); it != known.cend() && !turns.contains(*it)) turns.append(*it);
    if (turns.isEmpty()) turns.append(0);
    onGrid(p, rect, ink, stroke, [&] {
        if (turns.size() == 1) return drawArrow(p, arrowTo(turns.front()), 5.4);
        // 多个方向共用中间的一段直线。
        for (int turn : turns) {
            Arrow a = arrowTo(turn);
            const auto move = QTransform::fromTranslate(12 - a.path.elementAt(0).x, turn == 0 ? 0 : 3);
            a.path = move.map(a.path);
            a.tip = move.map(a.tip);
            p.save();
            if (turn != 0) { p.translate(12, 0); p.scale(.72, 1); p.translate(-12, 0); }
            drawArrow(p, a, 4.6);
            p.restore();
        }
    });
}

BrandChip::BrandChip(QWidget* parent) : Panel(PanelTone::Dark, parent), source_(overlayText(QStringLiteral("未定位"), 13, true, "chrome", this)) {
    setObjectName("brandChip");
    source_->setObjectName("navigationSource");
    setShape(kPill);
    connect(&clock_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    clock_.start(5000);
}
void BrandChip::setSource(const QString& text, int bars) {
    source_->setText(text);
    source_->adjustSize();
    source_->move(S + 244, S + (46 - source_->height()) / 2);
    bars_ = bars;
    const int width = 244 + source_->width() + 18;
    if (visible().width() != width) resize(width + 2 * S, height());
    update();
}
void BrandChip::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = body();
    const double y = r.center().y();
    paintArrowMark(p, {r.left() + 28, y + 1}, 26, QColor(c.chromeAccent), QColor(c.actionFrom).lighter(125));
    put(p, r.left() + 49, y, QStringLiteral("P1 导航"), 17, true, QColor(c.chromeText));
    p.setPen(QPen(QColor(255, 255, 255, 60), 1));
    p.drawLine(QPointF(r.left() + 132, y - 12), QPointF(r.left() + 132, y + 12));
    put(p, r.left() + 149, y, QTime::currentTime().toString("HH:mm"), 17, true, QColor(c.chromeText));
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 4; ++i) {
        const double h = 5 + 3.4 * i;
        QColor ink(c.chromeAccent);
        if (i >= bars_) ink = QColor(255, 255, 255, 60);
        p.setBrush(ink);
        p.drawRoundedRect(QRectF(r.left() + 215 + 5.5 * i, y + 7.5 - h, 3.4, h), 1.5, 1.5);
    }
}

SearchBox::SearchBox(QWidget* parent) : Panel(PanelTone::Light, parent), input(new QLineEdit), voice(new IconButton("mic", QStringLiteral("语音控制"), IconButton::Tone::Panel)),
    clear(new IconButton("close", QStringLiteral("清除搜索和目的地"), IconButton::Tone::Panel)) {
    setObjectName("poiSearchBar");
    setShape(kPill);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(S + 66, S, S + 8, S);
    row->setSpacing(4);
    input->setObjectName("poiSearchInput");
    input->setPlaceholderText(QStringLiteral("搜索目的地"));
    input->setAccessibleName(QStringLiteral("搜索目的地"));
    input->setProperty("bare", true);
    input->setFrame(false);
    input->setFont(sized(input->font(), 18, false));
    input->installEventFilter(this);
    row->addWidget(input, 1);
    voice->setObjectName("voiceControlButton");
    clear->setObjectName("poiSearchClose");
    for (auto* b : {voice, clear}) { b->setFixedSize(48, 48); row->addWidget(b); }
    connect(input, &QLineEdit::textChanged, this, [this] { refresh(); });
    refresh();
}
void SearchBox::refresh() {
    const bool text = !input->text().isEmpty();
    clear->setVisible(text);
    voice->setVisible(!text && voiceShown_);
    update();
}
bool SearchBox::eventFilter(QObject* watched, QEvent* e) {
    if (watched == input && (e->type() == QEvent::FocusIn || e->type() == QEvent::FocusOut)) setFocusRing(e->type() == QEvent::FocusIn);
    return Panel::eventFilter(watched, e);
}
void SearchBox::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = body();
    const QPointF centre(r.left() + r.height() / 2, r.center().y());
    disc(p, centre, r.height() / 2 - 9, QColor(c.selected));
    paintIcon(p, "search", QRectF(centre.x() - 12, centre.y() - 12, 24, 24), QColor(c.primary), 2.1);
}

ResultsPanel::ResultsPanel(QWidget* parent) : Panel(PanelTone::Light, parent), list(new QListWidget),
    order_(overlayText({}, 13, false, "muted")), empty_(overlayText({}, 14, false, "muted")) {
    setObjectName("poiResultsPanel");
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(S + 7, S + 16, S + 7, S + 9);
    column->setSpacing(8);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(15, 0, 15, 0);
    head->addWidget(overlayText(QStringLiteral("搜索结果"), 13, true, "muted"));
    head->addStretch();
    head->addWidget(order_);
    column->addLayout(head);
    list->setObjectName("poiResults");
    list->setAccessibleName(QStringLiteral("搜索结果"));
    list->setProperty("bare", true);
    list->setItemDelegate(new RowDelegate(list));
    list->setMouseTracking(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    column->addWidget(list, 1);
    empty_->setContentsMargins(15, 6, 15, 6);
    empty_->setWordWrap(true);
    column->addWidget(empty_);
}
void ResultsPanel::setSummary(const QString& order, const QString& empty) {
    order_->setText(order);
    empty_->setText(empty);
    empty_->setVisible(!empty.isEmpty());
    list->setVisible(empty.isEmpty());
}
int ResultsPanel::heightFor(int room) const {
    if (!empty_->text().isEmpty()) return std::min(room, 104);
    int rows = 0;
    for (int i = 0; i < std::min(6, list->count()); ++i) rows += list->sizeHintForRow(i);
    return std::min(room, 58 + rows);
}

PlaceCard::PlaceCard(QWidget* parent) : Panel(PanelTone::Light, parent), adjust(button(QStringLiteral("调整落点"))), plan(button(QStringLiteral("开始规划"), true)),
    star(new IconButton("star", QStringLiteral("收藏此地点"), IconButton::Tone::Panel)), title_(overlayText(QStringLiteral("目的地"), 14, false, "muted")),
    name_(elided(24, true)), address_(elided(14, false, "muted")), distance_(elided(14, true)) {
    setObjectName("placeCard");
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(S + 22, S + 10, S + 21, S + 22);
    column->setSpacing(0);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(42, 0, 0, 0);
    head->addWidget(title_);
    head->addStretch();
    star->setObjectName("favoritePlace");
    star->setFixedSize(44, 44);
    head->addWidget(star);
    column->addLayout(head);
    name_->setObjectName("placeName");
    column->addWidget(name_);
    column->addSpacing(8);
    address_->setObjectName("placeAddress");
    column->addWidget(address_);
    column->addSpacing(12);
    column->addWidget(rule(this));
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 0, 0, 0);
    distance_->setObjectName("placeDistance");
    row->addWidget(distance_, 1);
    adjust->setObjectName("adjustPlace");
    adjust->setProperty("variant", "link");
    static_cast<ActionButton*>(adjust)->setIconName("locate");
    row->addWidget(adjust);
    column->addSpacing(4);
    column->addLayout(row);
    column->addSpacing(6);
    plan->setObjectName("calculateRoute");
    plan->setMinimumHeight(54);
    static_cast<ActionButton*>(plan)->setIconName("route");
    column->addWidget(plan);
}
void PlaceCard::setPlace(const QString& name, const QString& address, const QString& distance) {
    setElided(name_, name);
    setElided(address_, address);
    setElided(distance_, distance);
}
void PlaceCard::setAdjusting(bool on) {
    title_->setText(on ? QStringLiteral("地图选点") : QStringLiteral("目的地"));
    adjust->setText(on ? QStringLiteral("拖动地图") : QStringLiteral("调整落点"));
}
void PlaceCard::setFavorite(bool on) {
    star->setIconName(on ? "starFilled" : "star");
    star->setAccented(on);
    star->setToolTip(on ? QStringLiteral("已收藏") : QStringLiteral("收藏此地点"));
}
void PlaceCard::setPlanning(bool busy) {
    static_cast<ActionButton*>(plan)->setBusy(busy);
    plan->setText(busy ? QStringLiteral("正在规划路线") : QStringLiteral("开始规划"));
    adjust->setEnabled(!busy);
}
void PlaceCard::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink(themeColors().pin);
    QColor tint = ink;
    tint.setAlpha(34);
    const QPointF centre(S + 38, S + 32);
    disc(p, centre, 16, tint);
    paintIcon(p, "flag", QRectF(centre.x() - 9, centre.y() - 9, 18, 18), ink, 2);
}

RouteCard::RouteCard(QWidget* parent) : QPushButton(parent) {
    setCheckable(true);
    setAutoExclusive(false);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setCompact(false);
}
constexpr int kRouteInset = 13;  // 路线卡与面板左右边的距离
void RouteCard::setCompact(bool on) { setFixedHeight(on ? 80 : 98); }
void RouteCard::setChoice(const RouteChoice& choice) {
    choice_ = choice;
    QStringList parts{choice.title, QStringLiteral("约 ") + minutesText(choice.seconds), distanceText(choice.metres)};
    for (const auto& text : {choice.note, choice.detail}) if (!text.isEmpty()) parts.append(text);
    setAccessibleName(parts.join(QStringLiteral("，")));
    setProperty("routeTitle", choice.title);
    update();
}
void RouteCard::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    constexpr Shape tile = inside(kSheet, kRouteInset + 1);
    const bool on = isChecked();
    if (on || underMouse()) {
        QColor tint = choice_.colour;
        tint.setAlpha(on ? 28 : 12);
        p.setBrush(tint);
        p.setPen(on ? QPen(choice_.colour, 1.4) : QPen(Qt::NoPen));
        p.drawPath(shapePath(r, tile));
        if (on) { p.setPen(Qt::NoPen); p.setBrush(choice_.colour); p.drawRoundedRect(QRectF(r.left() + 7, r.top() + 14, 4, r.height() - 28), 2, 2); }
    }
    if (hasFocus()) { p.setBrush(Qt::NoBrush); p.setPen(QPen(QColor(c.focus), 2)); p.drawPath(shapePath(r.adjusted(2, 2, -2, -2), inside(tile, 2))); }
    const bool compact = r.height() < 90;
    const double x = r.left() + 19, first = r.top() + (compact ? 16 : 20), last = r.top() + (compact ? 64 : 78);
    p.setPen(Qt::NoPen);
    p.setBrush(choice_.colour);
    p.drawRoundedRect(QRectF(x, first - 2, 19, 5), 2.5, 2.5);
    const double title = put(p, x + 28, first, choice_.title, 15, true, choice_.colour);
    if (choice_.recommended) {
        const QRectF badge(x + 28 + title + 16, first - 11, 46, 22);
        p.setPen(Qt::NoPen);
        p.setBrush(choice_.colour);
        p.drawPath(shapePath(badge, kPill));
        p.setFont(sized(p.font(), 12, true));
        p.setPen(themeIsDark() ? QColor(c.onPrimary) : QColor(Qt::white));
        p.drawText(badge, Qt::AlignCenter, QStringLiteral("推荐"));
    }
    const double y = r.top() + (compact ? 41 : 50);
    double at = x;
    // 数字大、单位小。
    for (const auto& part : minutesText(choice_.seconds).split(' ')) at += put(p, at, part.front().isDigit() ? y : y + 3, part, part.front().isDigit() ? (compact ? 25 : 29) : 14, true, QColor(c.text)) + 7;
    at = std::max(at + 6, x + 88);
    p.setPen(QPen(QColor(c.border), 1));
    p.drawLine(QPointF(at, y - 9), QPointF(at, y + 9));
    put(p, at + 16, y, distanceText(choice_.metres), 18, true, QColor(c.text));
    const auto small = sized(font(), 13, false);
    p.setFont(small);
    p.setPen(QColor(c.secondary));
    p.drawText(QRectF(r.left(), y - 10, r.width() - 24, 20), Qt::AlignRight | Qt::AlignVCenter, choice_.note);
    const QFontMetricsF fm(small);
    const double detail = choice_.detail.isEmpty() ? 0 : fm.horizontalAdvance(choice_.detail) + 14;
    p.drawText(QRectF(r.left(), last - 10, r.width() - 24, 20), Qt::AlignRight | Qt::AlignVCenter, choice_.detail);
    p.drawText(QRectF(x, last - 10, r.width() - 43 - detail, 20), Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(choice_.via, Qt::ElideRight, r.width() - 43 - detail));
    const QPointF mark(r.right() - 24, first + 3);
    if (on) {
        p.setPen(Qt::NoPen);
        p.setBrush(choice_.colour);
        p.drawEllipse(mark, 10, 10);
        paintIcon(p, "check", QRectF(mark.x() - 7, mark.y() - 7, 14, 14), themeIsDark() ? QColor(c.onPrimary) : QColor(Qt::white), 3);
    } else {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(c.control), 1.4));
        p.drawEllipse(mark, 9, 9);
    }
}

RoutePanel::RoutePanel(QWidget* parent) : Panel(PanelTone::Light, parent), back(new IconButton("back", QStringLiteral("返回，重新选择目的地"), IconButton::Tone::Panel)),
    start(button(QStringLiteral("开始导航"), true)), source(new QComboBox), from_(elided(16, true)), to_(elided(16, true)), note_(elided(12, false, "muted")), missing_(elided(12, false, "muted")) {
    setObjectName("routePanel");
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(S + kRouteInset, S + 8, S + kRouteInset, S + 23);
    column->setSpacing(6);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 0, 8, 0);
    back->setObjectName("routePanelBack");
    head->addWidget(back);
    head->addWidget(overlayText(QStringLiteral("路线方案"), 18, true));
    head->addStretch();
    source->setObjectName("navigationLocationSource");
    source->setAccessibleName(QStringLiteral("定位来源"));
    source->setFixedWidth(126);
    head->addWidget(source);
    column->addLayout(head);
    column->addWidget(rule(this));
    auto* ends = new QVBoxLayout;
    ends->setContentsMargins(42, 4, 12, 8);
    ends->setSpacing(6);
    for (auto* label : {from_, to_}) { label->setFixedHeight(32); ends->addWidget(label); }
    from_->setObjectName("routeFrom");
    to_->setObjectName("routeTo");
    column->addLayout(ends);
    column->addWidget(rule(this));
    const char* const names[kCards] = {"routeCardFastest", "routeCardFewerSignals", "routeCardDriving", "routeCardGeneral"};
    for (int i = 0; i < kCards; ++i) {
        cards[i] = new RouteCard;
        cards[i]->setObjectName(names[i]);
        column->addWidget(cards[i]);
    }
    note_->setObjectName("routeNote");
    missing_->setObjectName("routeMissing");
    for (auto* label : {note_, missing_}) {
        label->setContentsMargins(7, 0, 0, 0);
        column->addWidget(label);
    }
    column->addStretch(1);
    auto* foot = new QHBoxLayout;
    foot->setContentsMargins(7, 4, 7, 0);
    start->setObjectName("navigationStart");
    start->setMinimumHeight(54);
    static_cast<ActionButton*>(start)->setIconName("navigate");
    foot->addWidget(start);
    column->addLayout(foot);
}
void RoutePanel::setEndpoints(const QString& from, const QString& to) { setElided(from_, from); setElided(to_, to); update(); }
void RoutePanel::setNote(const QString& text, const QString& missing) {
    setElided(note_, text);
    note_->setVisible(!text.isEmpty());
    setElided(missing_, missing);
    missing_->setVisible(!missing.isEmpty());
}
void RoutePanel::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double x = S + 31, a = from_->geometry().center().y() + .5, b = to_->geometry().center().y() + .5;
    p.setPen(QPen(QColor(c.control), 1.4));
    p.drawLine(QPointF(x, a + 8), QPointF(x, b - 7));
    p.setPen(QPen(mapColors(themeIsDark()).route, 2.6));  // 与地图上的起点圆环同色
    p.setBrush(QColor(c.raised));
    p.drawEllipse(QPointF(x, a), 5.5, 5.5);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(c.pin));
    p.drawRoundedRect(QRectF(x - 5.5, b - 5.5, 11, 11), 3, 3);
}

GuidanceCard::GuidanceCard(QWidget* parent) : Panel(PanelTone::Dark, parent), state_(elided(13, false, "chromeAccent")) {
    setObjectName("guidanceCard");
    state_->setParent(this);
    state_->setObjectName("navigationState");
}
void GuidanceCard::setState(const QString& text, bool warn) {
    setElided(state_, text);
    state_->setVisible(warn);
    update();
}
void GuidanceCard::setGuidance(GuidanceKind kind, std::optional<double> metres, const QString& text, double progress) {
    kind_ = kind; metres_ = metres; text_ = text; progress_ = std::clamp(progress, 0., 1.);
    setAccessibleName(metres ? QStringLiteral("%1，%2").arg(distanceText(*metres), text) : text);
    update();
}
void GuidanceCard::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    constexpr double inset = 12;
    const QRectF r = body(), box(r.left() + inset, r.top() + inset, 108, r.height() - 2 * inset);
    p.setPen(Qt::NoPen);
    p.setBrush(actionFill(box));
    p.drawPath(shapePath(box, inside(kSheet, inset)));
    paintTurn(p, kind_, QRectF(box.center().x() - 34, box.center().y() - 34, 68, 68), QColor(c.onAction), 3.1);
    const double x = box.right() + 21, w = r.right() - 20 - x;
    const bool footer = state_->isVisibleTo(this);
    if (metres_) {
        // 数字与单位分开，单位用强调色。
        const bool km = *metres_ >= 1000;
        const double shown = km ? 0 : *metres_ >= 100 ? std::round(*metres_ / 10) * 10 : std::round(*metres_);
        const QString number = km ? QString::number(*metres_ / 1000, 'f', 1) : QString::number(shown, 'f', 0);
        const double n = put(p, x, r.top() + 41, number, 44, true, QColor(c.chromeText));
        put(p, x + n + 12, r.top() + 48, km ? QStringLiteral("公里") : QStringLiteral("米"), 21, true, QColor(c.chromeAccent));
    }
    // 长的指令缩小字号，再长则换成两行。
    int pixels = 25;
    while (pixels > 18 && QFontMetricsF(sized(font(), pixels, true)).horizontalAdvance(text_) > w) --pixels;
    p.setFont(sized(font(), pixels, true));
    p.setPen(QColor(c.chromeText));
    const QRectF line(x, metres_ ? r.top() + 72 : r.top() + 26, w, metres_ ? 40 : 76);
    if (metres_) p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(p.font()).elidedText(text_, Qt::ElideRight, w));
    else p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap, text_);
    if (footer) { state_->setGeometry(int(x), int(r.bottom()) - 34, int(w), 22); return; }
    if (!metres_) return;
    constexpr int dashes = 20;
    const double step = w / dashes;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < dashes; ++i) {
        p.setBrush(i < std::lround(progress_ * dashes) ? QColor(c.chromeAccent) : QColor(255, 255, 255, 62));
        p.drawRoundedRect(QRectF(x + i * step, r.bottom() - 26, step - 3.5, 3.6), 1.8, 1.8);
    }
}

SpeedCard::SpeedCard(QWidget* parent) : Panel(PanelTone::Light, parent) { setObjectName("speedCard"); setShape(kPill); }
void SpeedCard::setSpeed(std::optional<double> kmh, int limit) {
    kmh_ = kmh; limit_ = limit;
    const QString speed = kmh ? QStringLiteral("车速 %1 km/h").arg(std::lround(*kmh)) : QStringLiteral("车速未知");
    setAccessibleName(limit > 0 ? speed + QStringLiteral("，限速 %1").arg(limit) : speed);
    setToolTip(limit > 0 ? QString() : QStringLiteral("这段路没有限速数据"));
    update();
}
void SpeedCard::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    // 圆表盘加圆限速牌；没有限速时只剩表盘，整张卡是一个圆。
    const QRectF r = body();
    const bool over = kmh_ && limit_ > 0 && *kmh_ > limit_ + .5;
    const double half = r.height() / 2, radius = half - 7;
    const QPointF dial(r.left() + half, r.center().y());
    const QRectF ring(dial.x() - radius, dial.y() - radius, 2 * radius, 2 * radius);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(c.selected), 5, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(ring, 225 * 16, -270 * 16);
    if (kmh_ && limit_ > 0 && *kmh_ >= 1) {
        // 弧长为车速与限速之比，超速时整圈变红。
        p.setPen(QPen(QColor(over ? c.error : c.primary), 5, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(ring, 225 * 16, -int(270 * 16 * std::min(1., *kmh_ / limit_)));
    }
    p.setFont(sized(font(), 32, true));
    p.setPen(QColor(over ? c.error : c.text));
    p.drawText(QRectF(dial.x() - half, dial.y() - 28, 2 * half, 44), Qt::AlignCenter, kmh_ ? QString::number(std::lround(*kmh_)) : QStringLiteral("--"));
    p.setFont(sized(font(), 12, true));
    p.setPen(QColor(c.secondary));
    p.drawText(QRectF(dial.x() - half, dial.y() + 15, 2 * half, 18), Qt::AlignCenter, QStringLiteral("km/h"));
    if (limit_ <= 0) return;
    const QPointF centre(r.right() - half, r.center().y());
    p.setPen(QPen(QColor("#D74B3D"), 6));
    p.setBrush(Qt::white);
    p.drawEllipse(centre, 30, 30);
    p.setPen(QColor("#10253D"));
    p.setFont(sized(font(), limit_ >= 100 ? 22 : 27, true));
    p.drawText(QRectF(centre.x() - 30, centre.y() - 30, 60, 60), Qt::AlignCenter, QString::number(limit_));
}

LanePanel::LanePanel(QWidget* parent) : Panel(PanelTone::Dark, parent) { setObjectName("lanePanel"); }
void LanePanel::setLanes(const QStringList& lanes, GuidanceKind kind) { lanes_ = lanes; kind_ = kind; setProperty("laneCount", int(lanes.size())); update(); }
void LanePanel::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = body();
    constexpr double inset = 10, gap = 4;  // 每条车道的底色左右各让出 gap
    for (int i = 0; i < lanes_.size(); ++i) {
        const QRectF cell(r.left() + inset - gap + 60 * i, r.top() + inset, 60, r.height() - 2 * inset);
        const bool use = app::guidance::laneServes(lanes_[i], kind_);
        if (use) {
            p.setPen(Qt::NoPen);
            p.setBrush(actionFill(cell));
            p.drawPath(shapePath(cell.adjusted(gap, 0, -gap, 0), inside(kSheet, inset)));
        }
        if (i > 0) {
            p.setPen(QPen(QColor(255, 255, 255, 70), 1.4, Qt::DashLine));
            p.drawLine(QPointF(cell.left(), cell.top() + 6), QPointF(cell.left(), cell.bottom() - 6));
        }
        paintLane(p, lanes_[i], QRectF(cell.center().x() - 18, cell.center().y() - 19, 36, 38), QColor(use ? c.onAction : c.chromeMuted), 2.7);
    }
}

RoadChip::RoadChip(QWidget* parent) : Panel(PanelTone::Light, parent) { setObjectName("roadChip"); setShape(kPill); }
void RoadChip::setRoad(const QString& name) { if (name_ == name) return; name_ = name; setAccessibleName(QStringLiteral("当前道路：") + name); setProperty("road", name); update(); }
int RoadChip::widthNeeded() const { return std::min(320, int(QFontMetricsF(sized(font(), 18, true)).horizontalAdvance(name_)) + 76); }
void RoadChip::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    const auto& c = themeColors();
    QPainter p(this);
    const QRectF r = body();
    paintIcon(p, "navigate", QRectF(r.left() + 20, r.center().y() - 10, 20, 20), QColor(c.primary), 2);
    p.setFont(sized(font(), 18, true));
    p.setPen(QColor(c.text));
    p.drawText(r.adjusted(52, 0, -12, 0), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(p.font()).elidedText(name_, Qt::ElideRight, r.width() - 64));
}

Toast::Toast(QWidget* parent) : Panel(PanelTone::Dark, parent), text_(overlayText({}, 16, true, "chrome", this)) {
    setObjectName("mapToast");
    text_->setObjectName("mapToastText");
    text_->setWordWrap(true);
}
void Toast::setMessage(const QString& icon, const QString& text) { icon_ = icon; text_->setText(text); setAccessibleName(text); update(); }
QSize Toast::sizeFor(int room) const {
    const QFontMetrics fm(text_->font());
    const int most = std::max(120, room - 74);
    const auto box = fm.boundingRect(QRect(0, 0, most, 1000), Qt::TextWordWrap, text_->text());
    text_->setGeometry(S + 52, S, box.width() + 4, std::max(51, box.height() + 26));
    return {box.width() + 78, std::max(51, box.height() + 26)};
}
void Toast::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    QPainter p(this);
    const QRectF r = body();
    paintIcon(p, icon_, QRectF(r.left() + 17, r.center().y() - 11, 22, 22), QColor(themeColors().chromeAccent), 2);
}

CompassButton::CompassButton(QWidget* parent) : QPushButton(parent) {
    setObjectName("mapCompass");
    setAccessibleName(QStringLiteral("指南针：点一下让地图正北朝上"));
    setToolTip(QStringLiteral("正北朝上"));
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::TabFocus);
}
void CompassButton::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF centre = QRectF(rect()).center();
    const double radius = width() / 2. - S;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 6; ++i) { p.setBrush(QColor(12, 34, 58, themeIsDark() ? 13 : 8)); const double g = 9 * (1 - i / 6.); p.drawEllipse(centre + QPointF(0, 2), radius + g, radius + g); }
    QColor fill(underMouse() ? c.hover : c.panel);
    p.setBrush(fill);
    p.setPen(QPen(QColor(hasFocus() ? c.focus : c.panelEdge), hasFocus() ? 2 : 1));
    p.drawEllipse(centre, radius, radius);
    p.translate(centre);
    p.rotate(-bearing_);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(c.pin));
    p.drawPolygon(QPolygonF({QPointF(0, -9), QPointF(7.5, 5), QPointF(-7.5, 5)}));
    p.setBrush(QColor(themeIsDark() ? c.chromeMuted : c.chromeFrom));
    p.drawPolygon(QPolygonF({QPointF(0, 19), QPointF(7.5, 5), QPointF(-7.5, 5)}));
    p.setFont(sized(font(), 11, true));
    p.setPen(QColor(c.text));
    p.drawText(QRectF(-10, -26, 20, 14), Qt::AlignCenter, QStringLiteral("N"));
}

ToolPanel::ToolPanel(QWidget* parent) : Panel(PanelTone::Light, parent), layout_(new QVBoxLayout(this)) {
    setShape(kPill);
    layout_->setContentsMargins(S, S, S, S);
    layout_->setSpacing(0);
}
IconButton* ToolPanel::add(const QString& icon, const QString& name) {
    auto* b = new IconButton(icon, name, IconButton::Tone::Panel);
    b->setIconPixels(26);
    b->setFixedSize(57, 57);
    layout_->addWidget(b);
    ++count_;
    return b;
}
void ToolPanel::paintEvent(QPaintEvent* e) {
    Panel::paintEvent(e);
    QPainter p(this);
    p.setPen(QColor(themeColors().border));
    const QRectF r = body();
    for (int i = 1; i < count_; ++i) p.drawLine(QPointF(r.left() + 14, r.top() + 57 * i), QPointF(r.right() - 14, r.top() + 57 * i));
}

TripBar::TripBar(QWidget* parent) : QWidget(parent),
    pause(new IconButton("pause", QStringLiteral("暂停导航"), IconButton::Tone::Chrome)), speed(new IconButton({}, QStringLiteral("模拟速度"), IconButton::Tone::Chrome)),
    sound(new IconButton("sound", QStringLiteral("语音播报"), IconButton::Tone::Chrome)), mic(new IconButton("mic", QStringLiteral("语音控制"), IconButton::Tone::Chrome)),
    overview(new IconButton("overview", QStringLiteral("查看整条路线"), IconButton::Tone::Chrome)), stop(button(QStringLiteral("结束导航"))), name_(elided(20, true, "chrome")) {
    setObjectName("tripBar");
    setFixedHeight(92);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(82, 3, 27, 0);
    row->setSpacing(6);
    name_->setObjectName("tripDestination");
    name_->setMinimumWidth(80);
    name_->setMaximumWidth(260);
    row->addWidget(name_, 3);
    row->addSpacing(18);
    auto figure = [&](const QString& caption, const char* id) {
        auto* column = new QVBoxLayout;
        column->setSpacing(1);
        column->addStretch();
        column->addWidget(overlayText(caption, 13, false, "chromeMuted"));
        auto* line = new QHBoxLayout;
        line->setSpacing(6);
        Figure f{overlayText("--", 24, true, "chrome"), overlayText({}, 14, true, "chromeMuted")};
        f.value->setObjectName(id);
        line->addWidget(f.value);
        line->addWidget(f.unit, 1, Qt::AlignBottom);
        column->addLayout(line);
        column->addStretch();
        row->addSpacing(14);
        row->addLayout(column, 2);
        return f;
    };
    distance_ = figure(QStringLiteral("剩余距离"), "tripDistance");
    time_ = figure(QStringLiteral("剩余时间"), "tripTime");
    arrival_ = figure(QStringLiteral("预计到达"), "tripArrival");
    row->addSpacing(10);
    pause->setObjectName("navigationPause");
    speed->setObjectName("navigationSpeed");
    speed->setAccented(true);
    speed->setText(QStringLiteral("1×"));
    sound->setObjectName("navigationVoice");
    sound->setCheckable(true);
    sound->setChecked(true);
    mic->setObjectName("tripVoiceButton");
    overview->setObjectName("navigationOverview");
    overview->setText(QStringLiteral("全览"));
    for (auto* b : {pause, speed, sound, mic, overview}) { b->setFixedHeight(48); row->addWidget(b); }
    row->addSpacing(14);
    stop->setObjectName("navigationStop");
    stop->setProperty("variant", "chrome");
    stop->setMinimumHeight(50);
    stop->setMinimumWidth(150);
    row->addWidget(stop);
}
void TripBar::setDestination(const QString& name) { setElided(name_, name); }
void TripBar::setProgress(std::optional<double> metres, std::optional<double> seconds, double done) {
    const auto set = [](Figure& f, const QString& value, const QString& unit) { if (f.value->text() != value) f.value->setText(value); if (f.unit->text() != unit) f.unit->setText(unit); };
    if (metres) { const auto parts = distanceText(*metres).split(' '); set(distance_, parts[0], parts[1]); }
    else set(distance_, "--", {});
    if (seconds) {
        const int minutes = std::max(*seconds > 0 ? 1 : 0, int(std::lround(*seconds / 60)));
        if (minutes < 60) set(time_, QString::number(minutes), QStringLiteral("分钟"));
        else set(time_, QStringLiteral("%1:%2").arg(minutes / 60).arg(minutes % 60, 2, 10, QChar('0')), QStringLiteral("小时"));
        set(arrival_, QTime::currentTime().addSecs(int(*seconds)).toString("HH:mm"), {});
    } else { set(time_, "--", {}); set(arrival_, "--", {}); }
    if (done_ != done) { done_ = std::clamp(done, 0., 1.); update(); }
}
void TripBar::paintEvent(QPaintEvent*) {
    const auto& c = themeColors();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient fill(0, 0, width(), 0);
    fill.setColorAt(0, QColor(c.chromeFrom));
    fill.setColorAt(1, QColor(c.chromeTo));
    p.fillRect(rect(), fill);
    QColor track(c.chromeMuted);
    track.setAlpha(110);
    p.fillRect(QRectF(0, 0, width(), 3.5), track);
    const double x = width() * done_;
    p.fillRect(QRectF(0, 0, x, 3.5), QColor(c.chromeAccent));
    p.setPen(QPen(QColor(c.chromeAccent), 2));
    p.setBrush(Qt::white);
    p.drawEllipse(QPointF(std::clamp(x, 5., width() - 5.), 4.5), 3.6, 3.6);
    const QPointF flag(47, height() / 2. + 2);
    disc(p, flag, 21, QColor(c.chromeActive));
    paintIcon(p, "flag", QRectF(flag.x() - 11, flag.y() - 11, 22, 22), QColor(c.chromeAccent), 2);
    p.setPen(QColor(255, 255, 255, 46));
    for (const QWidget* at : {static_cast<QWidget*>(distance_.value), static_cast<QWidget*>(pause)}) {
        const double line = (at->isVisibleTo(this) ? at->x() : overview->x()) - 18;
        p.drawLine(QPointF(line, 24), QPointF(line, height() - 20));
    }
}

ConfirmBar::ConfirmBar(QWidget* parent) : Panel(PanelTone::Light, parent), no(button(QStringLiteral("取消"))), yes(button(QStringLiteral("确认"), true)), text_(overlayText({}, 15, true)) {
    setObjectName("voiceConfirm");
    setShape({kButton.radius + 12});  // 与右端的按钮同心
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(S + 28, S + 11, S + 12, S + 11);
    row->setSpacing(10);
    text_->setObjectName("voiceConfirmText");
    row->addWidget(text_);
    row->addSpacing(10);
    no->setObjectName("voiceConfirmNo");
    yes->setObjectName("voiceConfirmYes");
    row->addWidget(no);
    row->addWidget(yes);
}
void ConfirmBar::ask(const QString& question) { question_ = question; text_->setToolTip(question); text_->setAccessibleName(question); }
void ConfirmBar::fit(int room) {
    text_->setText(text_->fontMetrics().elidedText(question_, Qt::ElideMiddle, std::max(160, room - 280)));
    layout()->activate();
    resize(sizeHint());
}

EmptyMapCard::EmptyMapCard(QWidget* parent) : Panel(PanelTone::Light, parent), online(button(QStringLiteral("使用在线地图"), true)), download(button(QStringLiteral("下载离线地图"))), import(button(QStringLiteral("导入地图文件"))), choose(button(QStringLiteral("打开已有地图"))) {
    setObjectName("emptyMapCard");
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(S + 28, S + 26, S + 28, S + 26);
    column->setSpacing(12);
    column->addWidget(overlayText(QStringLiteral("还没有打开地图"), 22, true));
    column->addSpacing(6);
    online->setObjectName("emptyMapOnline");
    static_cast<ActionButton*>(online)->setIconName("globe");
    download->setObjectName("emptyMapDownload");
    static_cast<ActionButton*>(download)->setIconName("download");
    import->setObjectName("emptyMapImport");
    static_cast<ActionButton*>(import)->setIconName("upload");
    choose->setObjectName("emptyMapChoose");
    static_cast<ActionButton*>(choose)->setIconName("map");
    for (auto* b : {online, download, import, choose}) column->addWidget(b);
}
}  // namespace p1::ui
