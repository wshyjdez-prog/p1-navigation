#include "ui/common/Icons.h"

#include <QHash>
#include <QPainterPath>
#include <QPolygonF>

#include <cmath>
#include <functional>

namespace p1::ui {
namespace {
using Draw = std::function<void(QPainter&, const QColor&)>;

void polyline(QPainter& p, std::initializer_list<QPointF> points) { p.drawPolyline(QPolygonF(QList<QPointF>(points))); }
void polygon(QPainter& p, std::initializer_list<QPointF> points) { p.drawPolygon(QPolygonF(QList<QPointF>(points))); }
void line(QPainter& p, double x1, double y1, double x2, double y2) { p.drawLine(QPointF(x1, y1), QPointF(x2, y2)); }
void dot(QPainter& p, const QColor& ink, double x, double y, double r) {
    p.save(); p.setPen(Qt::NoPen); p.setBrush(ink); p.drawEllipse(QPointF(x, y), r, r); p.restore();
}
void filled(QPainter& p, const QColor& ink, const QPainterPath& path) {
    p.save(); p.setPen(Qt::NoPen); p.setBrush(ink); p.drawPath(path); p.restore();
}
QPainterPath star() {
    QPainterPath path;
    for (int i = 0; i < 10; ++i) {
        const double r = i % 2 ? 4.1 : 9.3, a = (-90 + i * 36) * std::acos(-1.) / 180;
        const QPointF at(12 + r * std::cos(a), 12.6 + r * std::sin(a));
        i ? path.lineTo(at) : path.moveTo(at);
    }
    path.closeSubpath();
    return path;
}
QPainterPath pin() {
    QPainterPath path(QPointF(12, 21.5));
    path.cubicTo(7, 16, 5, 13, 5, 9.7);
    path.arcTo(QRectF(5, 2.7, 14, 14), 180, -180);
    path.cubicTo(19, 13, 17, 16, 12, 21.5);
    path.closeSubpath();
    return path;
}
void speaker(QPainter& p) { polygon(p, {{4, 9.5}, {7.5, 9.5}, {12, 5.5}, {12, 18.5}, {7.5, 14.5}, {4, 14.5}}); }

const QHash<QString, Draw>& icons() {
    static const QHash<QString, Draw> all{
        {"map", [](QPainter& p, const QColor&) { polygon(p, {{3, 6}, {9, 3.5}, {15, 6}, {21, 3.5}, {21, 18}, {15, 20.5}, {9, 18}, {3, 20.5}}); line(p, 9, 3.5, 9, 18); line(p, 15, 6, 15, 20.5); }},
        {"star", [](QPainter& p, const QColor&) { p.drawPath(star()); }},
        {"starFilled", [](QPainter& p, const QColor& ink) { filled(p, ink, star()); p.drawPath(star()); }},
        {"history", [](QPainter& p, const QColor&) { p.drawArc(QRectF(3.5, 3.5, 17, 17), -150 * 16, 300 * 16); polyline(p, {{3.2, 4.8}, {3.8, 9.2}, {8.2, 8.6}}); polyline(p, {{12, 7.5}, {12, 12.3}, {15.5, 14.2}}); }},
        {"download", [](QPainter& p, const QColor&) { line(p, 12, 3.5, 12, 15); polyline(p, {{7.5, 10.8}, {12, 15.2}, {16.5, 10.8}}); polyline(p, {{3.5, 15}, {3.5, 20}, {20.5, 20}, {20.5, 15}}); }},
        {"globe", [](QPainter& p, const QColor&) { p.drawEllipse(QPointF(12, 12), 8.8, 8.8); p.drawEllipse(QPointF(12, 12), 3.9, 8.8); line(p, 3.2, 12, 20.8, 12); }},
        {"upload", [](QPainter& p, const QColor&) { line(p, 12, 15, 12, 4); polyline(p, {{7.5, 8.4}, {12, 4}, {16.5, 8.4}}); polyline(p, {{3.5, 15}, {3.5, 20}, {20.5, 20}, {20.5, 15}}); }},
        {"sliders", [](QPainter& p, const QColor&) {
             const double y[3] = {6, 12, 18}, x[3] = {15.5, 8.5, 14};
             for (int i = 0; i < 3; ++i) { line(p, 3.5, y[i], x[i] - 2.4, y[i]); line(p, x[i] + 2.4, y[i], 20.5, y[i]); p.drawEllipse(QPointF(x[i], y[i]), 2.4, 2.4); } }},
        {"mic", [](QPainter& p, const QColor&) { p.drawRoundedRect(QRectF(8.7, 2.8, 6.6, 11.4), 3.3, 3.3); p.drawArc(QRectF(5.2, 6.2, 13.6, 11.6), 180 * 16, 180 * 16); line(p, 12, 17.8, 12, 21.2); line(p, 8.8, 21.2, 15.2, 21.2); }},
        {"search", [](QPainter& p, const QColor&) { p.drawEllipse(QPointF(10.6, 10.6), 6.6, 6.6); line(p, 15.5, 15.5, 20.6, 20.6); }},
        {"close", [](QPainter& p, const QColor&) { line(p, 6, 6, 18, 18); line(p, 18, 6, 6, 18); }},
        {"back", [](QPainter& p, const QColor&) { line(p, 4, 12, 20, 12); polyline(p, {{10.5, 5.5}, {4, 12}, {10.5, 18.5}}); }},
        {"chevron", [](QPainter& p, const QColor&) { polyline(p, {{9.5, 5.5}, {16, 12}, {9.5, 18.5}}); }},
        {"layers", [](QPainter& p, const QColor&) { polygon(p, {{12, 3}, {21, 7.8}, {12, 12.6}, {3, 7.8}}); polyline(p, {{3, 12.2}, {12, 17}, {21, 12.2}}); polyline(p, {{3, 16.5}, {12, 21.3}, {21, 16.5}}); }},
        {"plus", [](QPainter& p, const QColor&) { line(p, 12, 4.5, 12, 19.5); line(p, 4.5, 12, 19.5, 12); }},
        {"minus", [](QPainter& p, const QColor&) { line(p, 4.5, 12, 19.5, 12); }},
        {"locate", [](QPainter& p, const QColor& ink) {
             p.drawEllipse(QPointF(12, 12), 6.8, 6.8); dot(p, ink, 12, 12, 2.3);
             line(p, 12, 2, 12, 5.2); line(p, 12, 18.8, 12, 22); line(p, 2, 12, 5.2, 12); line(p, 18.8, 12, 22, 12); }},
        {"flag", [](QPainter& p, const QColor&) { line(p, 5, 3.5, 5, 21); polyline(p, {{5, 4.5}, {19.5, 4.5}, {16, 9.2}, {19.5, 14}, {5, 14}}); }},
        {"pin", [](QPainter& p, const QColor&) { p.drawPath(pin()); p.drawEllipse(QPointF(12, 9.7), 2.6, 2.6); }},
        {"car", [](QPainter& p, const QColor&) {
             polyline(p, {{4.5, 11}, {6.6, 5.5}, {17.4, 5.5}, {19.5, 11}}); p.drawRoundedRect(QRectF(3, 11, 18, 7), 1.5, 1.5);
             line(p, 5, 18, 5, 20.2); line(p, 19, 18, 19, 20.2); line(p, 6.4, 14.5, 8.4, 14.5); line(p, 15.6, 14.5, 17.6, 14.5); }},
        {"route", [](QPainter& p, const QColor&) { polyline(p, {{6, 20.5}, {6, 15}, {9.5, 11}, {19.5, 11}}); polyline(p, {{15, 6.3}, {19.8, 11}, {15, 15.7}}); line(p, 6, 11, 6, 7.5); }},
        {"navigate", [](QPainter& p, const QColor&) { polygon(p, {{12, 3}, {19.5, 20.5}, {12, 16.6}, {4.5, 20.5}}); }},
        {"pause", [](QPainter& p, const QColor&) { line(p, 8.5, 5.5, 8.5, 18.5); line(p, 15.5, 5.5, 15.5, 18.5); }},
        {"play", [](QPainter& p, const QColor&) { polygon(p, {{7.5, 5}, {18.5, 12}, {7.5, 19}}); }},
        {"sound", [](QPainter& p, const QColor&) { speaker(p); p.drawArc(QRectF(10.5, 8, 8, 8), -55 * 16, 110 * 16); p.drawArc(QRectF(8, 4.5, 15, 15), -52 * 16, 104 * 16); }},
        {"mute", [](QPainter& p, const QColor&) { speaker(p); line(p, 15.5, 9.5, 20.5, 14.5); line(p, 20.5, 9.5, 15.5, 14.5); }},
        {"overview", [](QPainter& p, const QColor&) { polyline(p, {{4, 8.5}, {4, 4}, {8.5, 4}}); polyline(p, {{15.5, 4}, {20, 4}, {20, 8.5}}); polyline(p, {{20, 15.5}, {20, 20}, {15.5, 20}}); polyline(p, {{8.5, 20}, {4, 20}, {4, 15.5}}); }},
        {"museum", [](QPainter& p, const QColor&) { polygon(p, {{3.5, 9}, {12, 3.8}, {20.5, 9}}); for (double x : {6., 10., 14., 18.}) line(p, x, 11.5, x, 17.5); line(p, 3.5, 20.2, 20.5, 20.2); }},
        {"parking", [](QPainter& p, const QColor&) { line(p, 8, 20.5, 8, 4); QPainterPath bowl(QPointF(8, 4)); bowl.lineTo(12.5, 4); bowl.arcTo(QRectF(8, 4, 9.4, 9.4), 90, -180); bowl.lineTo(8, 13.4); p.drawPath(bowl); }},
        {"station", [](QPainter& p, const QColor& ink) { p.drawRoundedRect(QRectF(5.5, 3.5, 13, 14), 2.5, 2.5); line(p, 5.5, 11, 18.5, 11); dot(p, ink, 9, 14.3, 1.1); dot(p, ink, 15, 14.3, 1.1); line(p, 8.5, 17.5, 6.5, 21); line(p, 15.5, 17.5, 17.5, 21); }},
        {"shop", [](QPainter& p, const QColor&) { polygon(p, {{5, 8}, {19, 8}, {20, 20.5}, {4, 20.5}}); p.drawArc(QRectF(8.3, 3.5, 7.4, 9), 0, 180 * 16); }},
        {"food", [](QPainter& p, const QColor&) { line(p, 7.5, 3.5, 7.5, 20.5); polyline(p, {{4.8, 3.5}, {4.8, 8.4}, {7.5, 10.4}, {10.2, 8.4}, {10.2, 3.5}}); line(p, 16.5, 3.5, 16.5, 20.5); polyline(p, {{16.5, 3.5}, {19.6, 7}, {19.6, 12.5}, {16.5, 12.5}}); }},
        {"school", [](QPainter& p, const QColor&) { polygon(p, {{12, 4.5}, {22, 9}, {12, 13.5}, {2, 9}}); polyline(p, {{6, 11}, {6, 16}, {12, 19}, {18, 16}, {18, 11}}); line(p, 22, 9, 22, 15); }},
        {"tree", [](QPainter& p, const QColor&) { polygon(p, {{12, 3}, {18.5, 16}, {5.5, 16}}); line(p, 12, 11, 12, 21); }},
        {"fuel", [](QPainter& p, const QColor&) { p.drawRoundedRect(QRectF(4.5, 3.8, 9.5, 16.7), 1.5, 1.5); line(p, 4.5, 10.3, 14, 10.3); polyline(p, {{14, 12.5}, {17.2, 12.5}, {17.2, 17.8}, {19.8, 17.8}, {19.8, 8.6}, {17, 5.8}}); }},
        {"health", [](QPainter& p, const QColor&) { p.drawRoundedRect(QRectF(3.8, 3.8, 16.4, 16.4), 2.5, 2.5); line(p, 12, 8, 12, 16); line(p, 8, 12, 16, 12); }},
        {"grid", [](QPainter& p, const QColor&) { for (double x : {4., 13.6}) for (double y : {4., 13.6}) p.drawRoundedRect(QRectF(x, y, 6.4, 6.4), 1.2, 1.2); }},
        {"folder", [](QPainter& p, const QColor&) { polygon(p, {{3, 5}, {9, 5}, {11.5, 8}, {21, 8}, {21, 19.5}, {3, 19.5}}); }},
        {"code", [](QPainter& p, const QColor&) { polyline(p, {{8, 5.5}, {2.5, 12}, {8, 18.5}}); polyline(p, {{16, 5.5}, {21.5, 12}, {16, 18.5}}); }},
        {"sun", [](QPainter& p, const QColor&) { p.drawEllipse(QPointF(12, 12), 4, 4); p.save(); p.translate(12, 12); for (int i = 0; i < 8; ++i) { line(p, 0, -10, 0, -7.6); p.rotate(45); } p.restore(); }},
        {"moon", [](QPainter& p, const QColor&) { QPainterPath a, b; a.addEllipse(QPointF(11.5, 12.5), 8, 8); b.addEllipse(QPointF(15.5, 9), 7, 7); p.drawPath(a.subtracted(b)); }},
        {"check", [](QPainter& p, const QColor&) { polyline(p, {{5, 12.5}, {10, 17.3}, {19, 7}}); }},
        {"trash", [](QPainter& p, const QColor&) { line(p, 4, 6.5, 20, 6.5); polyline(p, {{9, 6.5}, {9, 3.5}, {15, 3.5}, {15, 6.5}}); polyline(p, {{6, 6.5}, {7, 20.5}, {17, 20.5}, {18, 6.5}}); line(p, 10, 10.5, 10, 16.5); line(p, 14, 10.5, 14, 16.5); }},
        {"edit", [](QPainter& p, const QColor&) { polygon(p, {{4, 20}, {5, 15.5}, {16, 4.5}, {19.5, 8}, {8.5, 19}}); line(p, 13.5, 7, 17, 10.5); }},
        {"help", [](QPainter& p, const QColor& ink) { p.drawEllipse(QPointF(12, 12), 8.8, 8.8); QPainterPath hook(QPointF(9.3, 9.7)); hook.cubicTo(9.3, 6.3, 14.7, 6.3, 14.7, 9.6); hook.cubicTo(14.7, 11.7, 12, 11.7, 12, 13.8); p.drawPath(hook); dot(p, ink, 12, 16.7, 1.2); }},
        {"info", [](QPainter& p, const QColor& ink) { p.drawEllipse(QPointF(12, 12), 8.8, 8.8); line(p, 12, 11, 12, 16.4); dot(p, ink, 12, 7.8, 1.2); }},
    };
    return all;
}
}  // namespace

void paintIcon(QPainter& p, const QString& name, const QRectF& rect, const QColor& ink, double stroke) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(rect.topLeft());
    p.scale(rect.width() / 24., rect.height() / 24.);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(ink, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const auto it = icons().constFind(name);
    if (it != icons().cend()) (*it)(p, ink);
    else dot(p, ink, 12, 12, 3);
    p.restore();
}

QString placeIcon(const QString& category, const QString& kind) {
    if (kind == "museum" || kind == "gallery" || kind == "library" || kind == "theatre" || kind == "arts_centre" || kind == "townhall" || category == "historic") return QStringLiteral("museum");
    if (kind.startsWith("parking")) return QStringLiteral("parking");
    if (category == "railway" || category == "public_transport" || kind == "bus_station") return QStringLiteral("station");
    if (category == "shop" || kind == "marketplace") return QStringLiteral("shop");
    if (kind == "restaurant" || kind == "cafe" || kind == "fast_food" || kind == "bar" || kind == "food_court" || kind == "pub") return QStringLiteral("food");
    if (kind == "school" || kind == "university" || kind == "college" || kind == "kindergarten") return QStringLiteral("school");
    if (kind == "fuel" || kind == "charging_station") return QStringLiteral("fuel");
    if (kind == "hospital" || kind == "clinic" || kind == "pharmacy" || kind == "doctors" || category == "healthcare") return QStringLiteral("health");
    if (category == "leisure" || kind == "attraction" || kind == "viewpoint" || kind == "zoo") return QStringLiteral("tree");
    return QStringLiteral("pin");
}
}  // namespace p1::ui
