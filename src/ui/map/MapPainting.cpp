#include "ui/map/MapPainting.h"

#include "ui/common/Panel.h"
#include "ui/map/MapFrame.h"
#include "ui/map/TilePyramid.h"

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QLinearGradient>
#include <QPainterPath>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <functional>
#include <tuple>

namespace p1::ui {
using renderer::MapCamera;
namespace {
const double kPi = std::acos(-1.);
double cosLatitude(QPointF world) { return std::cos(mapUnproject(world).y() * kPi / 180.); }

// Simulated GPS fixes: soft, semi-transparent blobs that fade with age, plus
// the reported-accuracy circle of the newest fix. The vehicle icon is clipped
// out to keep it readable.
void drawGpsCloud(QPainter& p, const QVector<GpsDot>& dots, const std::function<QPointF(QPointF)>& screen,
                  double metresPerPixel, QColor color, std::optional<QPointF> marker, QSize size) {
    if (dots.isEmpty()) return;
    QPainterPath visible;
    visible.addRect(QRectF(QPointF(), size));
    if (marker) { QPainterPath hole; hole.addEllipse(*marker, 18, 18); visible = visible.subtracted(hole); }
    p.save();
    p.setClipPath(visible);
    p.setPen(Qt::NoPen);
    for (const auto& dot : dots) {
        const auto c = screen(dot.geo);
        const double radius = dot.latest ? 13 : 11;
        const int alpha = int(std::lround(185 * (1 - .7 * std::clamp(dot.age, 0., 1.))));
        QColor core = color, mid = color, edge = color;
        core.setAlpha(alpha);
        mid.setAlpha(alpha * 45 / 100);
        edge.setAlpha(0);
        QRadialGradient blur(c, radius);
        blur.setColorAt(0, core);
        blur.setColorAt(.45, mid);
        blur.setColorAt(1, edge);
        p.setBrush(blur);
        p.drawEllipse(c, radius, radius);
        if (dot.latest && metresPerPixel > 0) {
            const double r = dot.accuracyM / metresPerPixel;
            if (r >= 8) {
                QColor fill = color, ring = color;
                fill.setAlpha(26);
                ring.setAlpha(110);
                p.setBrush(fill);
                p.setPen(QPen(ring, 1, Qt::DashLine));
                p.drawEllipse(c, r, r);
                p.setPen(Qt::NoPen);
            }
            QColor dotCore = color;
            dotCore.setAlpha(210);
            p.setBrush(dotCore);
            p.drawEllipse(c, 2.5, 2.5);
        }
    }
    p.restore();
}
QPainterPath poiPinPath(QPointF tip, double scale) {
    const double r = 9 * scale, cy = tip.y() - kPoiPinHeadY * scale, x = tip.x();
    QPainterPath pin;
    pin.setFillRule(Qt::OddEvenFill);
    pin.moveTo(tip);
    pin.cubicTo(QPointF(x - 2.5 * scale, tip.y() - 6 * scale), QPointF(x - r, cy + 6 * scale), QPointF(x - r, cy));
    pin.arcTo(QRectF(x - r, cy - r, 2 * r, 2 * r), 180, -180);
    pin.cubicTo(QPointF(x + r, cy + 6 * scale), QPointF(x + 2.5 * scale, tip.y() - 6 * scale), tip);
    pin.closeSubpath();
    pin.addEllipse(QPointF(x, cy), r * .42, r * .42);
    return pin;
}
// First five characters of a POI name; longer names end with an ellipsis.
QString poiShortName(const QString& name) {
    const auto chars = name.trimmed().toUcs4();
    if (chars.size() <= 5) return name.trimmed();
    return QString::fromUcs4(reinterpret_cast<const char32_t*>(chars.constData()), 5) + QStringLiteral("…");
}
QFont sized(QFont font, int pixels, bool bold) { font.setPixelSize(pixels); font.setBold(bold); return font; }

void haloText(QPainter& p, QPointF baseline, const QString& text, const QColor& ink, const QColor& halo) {
    QPainterPath path;
    path.addText(baseline, p.font(), text);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(halo, 3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawPath(path);
}
// 旗标上方的白色名称气泡。
void nameBubble(QPainter& p, QPointF tip, double above, const QString& text, QSize size, const Colors& c, bool dark) {
    p.setFont(sized(p.font(), 15, true));
    const QFontMetricsF fm(p.font());
    const QString shown = fm.elidedText(text, Qt::ElideRight, 260);
    const double w = fm.horizontalAdvance(shown) + 36;
    QRectF box(tip.x() - w / 2, tip.y() - above - 38, w, 38);
    box.moveLeft(std::clamp(box.left(), 4., std::max(4., size.width() - w - 4)));
    paintPanelShadow(p, box, kPill, dark);
    p.setPen(QPen(QColor(c.panelEdge), 1));
    p.setBrush(QColor(c.panel));
    p.drawPath(shapePath(box, kPill));
    p.setPen(QColor(c.text));
    p.drawText(box, Qt::AlignCenter, shown);
}

// 屏幕上一条路线的标注点：离其他路线最远、又在可用区域内的位置。
std::optional<QPointF> bubbleAnchor(const QVector<QPointF>& line, const QVector<QPointF>& other, const QRectF& room) {
    if (line.size() < 2) return {};
    double length = 0;
    for (int i = 1; i < line.size(); ++i) length += QLineF(line[i - 1], line[i]).length();
    std::optional<QPointF> best;
    double bestScore = -1, passed = 0, next = length * .06;
    const double step = std::max(length * .04, 1.);
    for (int i = 1; i < line.size(); ++i) {
        const QLineF part(line[i - 1], line[i]);
        const double l = part.length();
        for (; l > 0 && next <= passed + l && next <= length * .94; next += step) {
            const QPointF at = part.pointAt((next - passed) / l);
            if (!room.contains(at)) continue;
            double gap = 160;
            for (int k = 0; k < other.size(); k += std::max(1, int(other.size() / 200))) gap = std::min(gap, QLineF(at, other[k]).length());
            const double score = gap + 40 * (1 - std::abs(next / length - .5) * 2);
            if (score > bestScore) { bestScore = score; best = at; }
        }
        passed += l;
    }
    return best;
}
QVector<QPointF> onScreen(const QVector<QPointF>& route, const MapCamera& camera) {
    QVector<QPointF> out;
    const int step = std::max(1, int(route.size() / 1500));
    for (int i = 0; i < route.size(); i += step) out.append(camera.screen(mapProject(route[i])));
    return out;
}
void routeBubbles(QPainter& p, const MapContent& c, const MapCamera& camera) {
    if (c.routeLabel.isEmpty() || !camera.flat()) return;
    QVector<QVector<QPointF>> lines{onScreen(c.state.route, camera)};
    for (const auto& other : c.others) lines.append(onScreen(other.points, camera));
    const auto apartFrom = [&](int index) {
        QVector<QPointF> rest;
        for (int i = 0; i < lines.size(); ++i) if (i != index) rest += lines[i];
        return rest;
    };
    const QRectF room = QRectF(QPointF(), camera.size).adjusted(30, 90, -110, -60);
    QVector<QRectF> used = c.covered;
    // Keep the start ring and the destination flag visible.
    if (c.start) used.append(QRectF(camera.screen(mapProject(*c.start)) - QPointF(14, 14), QSizeF(28, 28)));
    if (c.end) used.append(QRectF(camera.screen(mapProject(*c.end)) - QPointF(24, 52), QSizeF(48, 60)));
    const auto& t = c.ui;
    auto draw = [&](const QVector<QPointF>& line, const QVector<QPointF>& apart, const QString& label, const QColor& colour, bool chosen) {
        const auto at = bubbleAnchor(line, apart, room);
        if (!at) return;
        p.setFont(sized(p.font(), 15, true));
        const QFontMetricsF fm(p.font());
        const auto parts = label.split('|');
        const double a = fm.horizontalAdvance(parts.value(0)), b = fm.horizontalAdvance(parts.value(1)), w = a + b + 70;
        std::optional<QRectF> spot;
        for (const QPointF& shift : {QPointF(0, -58), QPointF(0, 58), QPointF(110, -48), QPointF(-110, -48), QPointF(120, 44), QPointF(-120, 44)}) {
            QRectF box(at->x() + shift.x() - w / 2, at->y() + shift.y() - 20, w, 40);
            const bool free = QRectF(QPointF(), camera.size).adjusted(6, 6, -6, -6).contains(box)
                && std::none_of(used.cbegin(), used.cend(), [&](const QRectF& r) { return r.adjusted(-6, -6, 6, 6).intersects(box); });
            if (free) { spot = box; break; }
        }
        if (!spot) return;
        used.append(*spot);
        const QPointF foot(std::clamp(at->x(), spot->left() + 20, spot->right() - 20), at->y() < spot->center().y() ? spot->top() : spot->bottom());
        p.setPen(QPen(colour, 1.6));
        p.drawLine(foot, *at);
        p.setBrush(Qt::white);
        p.drawEllipse(*at, 3.6, 3.6);
        paintPanelShadow(p, *spot, kPill, c.dark);
        p.setPen(QPen(chosen ? colour.darker(112) : QColor(t.panelEdge), 1));
        p.setBrush(chosen ? (c.dark ? colour.darker(145) : colour) : QColor(t.panel));  // 深色下压暗，保证白字可读
        p.drawPath(shapePath(*spot, kPill));
        const QColor ink = chosen ? QColor(Qt::white) : QColor(t.text);
        p.setPen(Qt::NoPen);
        p.setBrush(chosen ? QColor(255, 255, 255, 215) : colour);
        p.drawEllipse(QPointF(spot->left() + 18, spot->center().y()), 5, 5);
        p.setPen(ink);
        p.drawText(QRectF(spot->left() + 30, spot->top(), a + 4, 40), Qt::AlignVCenter, parts.value(0));
        QColor rule = ink;
        rule.setAlpha(80);
        p.setPen(rule);
        p.drawLine(QPointF(spot->left() + 41 + a, spot->center().y() - 8), QPointF(spot->left() + 41 + a, spot->center().y() + 8));
        p.setPen(ink);
        p.drawText(QRectF(spot->left() + 52 + a, spot->top(), b + 4, 40), Qt::AlignVCenter, parts.value(1));
    };
    draw(lines[0], apartFrom(0), c.routeLabel, c.routeColour.value_or(c.colors.route), true);
    for (int i = 0; i < c.others.size(); ++i) draw(lines[i + 1], apartFrom(i + 1), c.others[i].label, c.others[i].colour, false);
}

// ── 倾斜视角里的路线：贴在地面上的带子，近宽远窄 ──────────────────────
struct Ground {
    const MapCamera& camera;
    QRectF screen;
    explicit Ground(const MapCamera& c) : camera(c), screen(QRectF(QPointF(), c.size).adjusted(-60, -60, 60, 60)) {}
    bool ahead(QPointF world) const { return camera.project(world).has_value(); }
    // 把一段线截到眼睛前方；完全在后方时返回空。
    std::optional<QLineF> clip(QPointF a, QPointF b) const {
        const bool va = ahead(a), vb = ahead(b);
        if (va && vb) return QLineF(a, b);
        if (!va && !vb) return {};
        QPointF good = va ? a : b, bad = va ? b : a;
        for (int i = 0; i < 12; ++i) { const QPointF m = (good + bad) / 2; (ahead(m) ? good : bad) = m; }
        return va ? QLineF(a, good) : QLineF(good, b);
    }
};
// 带子的轮廓：每段一个四边形，转折处补一个圆。half 为半宽（世界米），近处不小于 minPixels 像素。
QPainterPath band(const Ground& g, const QVector<QPointF>& line, double half, double minPixels, double offset = 0) {
    QPainterPath path;
    path.setFillRule(Qt::WindingFill);
    QPointF before;
    for (int i = 1; i < line.size(); ++i) {
        const auto part = g.clip(line[i - 1], line[i]);
        if (!part || part->length() < 1e-6) continue;
        const QPointF along = (part->p2() - part->p1()) / part->length(), side(-along.y(), along.x());
        const auto wide = [&](QPointF at) { return std::max(half, minPixels / g.camera.pixelsPerMetreAt(at)); };
        const double wa = wide(part->p1()), wb = wide(part->p2());
        const QPointF a = part->p1() + side * offset, b = part->p2() + side * offset;
        const QPolygonF quad({g.camera.screen(a + side * wa), g.camera.screen(b + side * wb), g.camera.screen(b - side * wb), g.camera.screen(a - side * wa)});
        if (quad.boundingRect().intersects(g.screen)) {
            path.addPolygon(quad);
            path.closeSubpath();
            if (!before.isNull() && before.x() * along.x() + before.y() * along.y() < .9995) {
                QPolygonF round;
                for (int k = 0; k < 12; ++k) { const double r = -k * kPi / 6; round.append(g.camera.screen(a + QPointF(std::cos(r), std::sin(r)) * wa)); }
                path.addPolygon(round);
                path.closeSubpath();
            }
        }
        before = along;
    }
    return path;
}
// 沿线每隔 spacing 调用一次 at(位置, 方向)，到 limit 为止。
void along(const QVector<QPointF>& line, double first, double spacing, double limit, const std::function<void(QPointF, QPointF)>& at) {
    double next = first, passed = 0;
    for (int i = 1; i < line.size() && passed < limit; ++i) {
        const QLineF part(line[i - 1], line[i]);
        const double l = part.length();
        if (l <= 0) continue;
        const QPointF direction = (part.p2() - part.p1()) / l;
        for (; next <= passed + l && next <= limit; next += spacing) at(part.p1() + direction * (next - passed), direction);
        passed += l;
    }
}
void paintGroundRoute(QPainter& p, const MapContent& c, const MapCamera& camera) {
    const Ground g(camera);
    const double unit = 1 / std::max(.1, cosLatitude(camera.view.center()));  // 1 米对应的世界坐标长度
    p.setPen(Qt::NoPen);
    // 车道数已标注的路面；宽度取每条车道 3.3 米。
    constexpr double lane = 3.3;
    for (const auto& surface : c.surfaces) {
        const double half = surface.lanes * lane / 2 * unit;
        p.setBrush(c.dark ? QColor("#33485C") : QColor("#E9EEF3"));
        p.drawPath(band(g, surface.world, half + .7 * unit, 0));
        p.setBrush(c.colors.asphalt);
        p.drawPath(band(g, surface.world, half, 0));
        QPainterPath marks;
        marks.setFillRule(Qt::WindingFill);
        for (int k = 1; k < surface.lanes; ++k) {
            const double offset = (k * lane - surface.lanes * lane / 2) * unit;
            along(surface.world, 2 * unit, 11 * unit, 420 * unit, [&](QPointF at, QPointF direction) {
                const QPointF side(-direction.y(), direction.x());
                marks.addPath(band(g, {at + side * offset, at + side * offset + direction * 4.5 * unit}, .09 * unit, .5));
            });
        }
        p.setBrush(QColor(255, 255, 255, 200));
        p.drawPath(marks);
    }
    const auto route = c.driven ? routeAhead(c.state.route, *c.driven) : c.state.route;
    if (route.size() < 2) return;
    // 只处理看得见的一段：倾斜视角最多看到几公里。
    QVector<QPointF> world;
    double length = 0;
    const double limit = c.vehicle ? 6000 * unit : 1e12;
    for (const auto& geo : route) {
        const auto w = mapProject(geo);
        if (!world.isEmpty()) length += QLineF(world.back(), w).length();
        world.append(w);
        if (length > limit) break;
    }
    const QColor colour = c.routeColour.value_or(c.colors.route);
    p.setPen(Qt::NoPen);
    p.setBrush(c.dark ? QColor("#0B2A55") : QColor("#0B4AA6"));
    p.drawPath(band(g, world, 4.9 * unit, 6));
    p.setBrush(colour);
    p.drawPath(band(g, world, 4.1 * unit, 4.4));
    along(world, 16 * unit, 34 * unit, 1500 * unit, [&](QPointF at, QPointF direction) {
        const double pixels = camera.pixelsPerMetreAt(at) * unit;
        if (pixels < 1.1 || !g.ahead(at)) return;
        const QPointF side(-direction.y(), direction.x());
        const QPolygonF arrow({camera.screen(at - direction * 1.3 * unit - side * 1.7 * unit), camera.screen(at + direction * 1.3 * unit), camera.screen(at - direction * 1.3 * unit + side * 1.7 * unit)});
        if (!g.screen.contains(arrow.boundingRect())) return;
        p.setPen(QPen(QColor(255, 255, 255, 235), std::clamp(pixels * .75, 1.2, 7.), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::NoBrush);
        p.drawPolyline(arrow);
    });
}

// 给整行文字描边很慢（2 倍屏上的来源说明约 30 毫秒），而比例尺和来源说明很少变化：画一次，之后直接用。
// 平面地图在工作线程里画，所以用 QImage，每个线程各存一份。
void keptHaloText(QPainter& p, QPointF baseline, const QString& text, const QColor& ink, const QColor& halo) {
    constexpr double kMargin = 4;
    constexpr int kKept = 16;
    thread_local QHash<QString, QImage> kept;
    const QTransform device = p.deviceTransform();
    const double scale = device.m11();
    const QFontMetricsF fm(p.font());
    const QString key = QStringLiteral("%1/%2/%3/%4/%5").arg(p.font().key(), ink.name(QColor::HexArgb), halo.name(QColor::HexArgb)).arg(scale).arg(text);
    auto found = kept.constFind(key);
    if (found == kept.cend()) {
        if (kept.size() >= kKept) kept.clear();
        QImage image((QSizeF(fm.horizontalAdvance(text) + 2 * kMargin, fm.height() + 2 * kMargin) * scale).toSize() + QSize(1, 1), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        image.setDevicePixelRatio(scale);
        QPainter q(&image);
        q.setRenderHints(p.renderHints());
        q.setFont(p.font());
        haloText(q, QPointF(kMargin, kMargin + fm.ascent()), text, ink, halo);
        q.end();
        found = kept.insert(key, image);
    }
    // 对齐到实际像素，文字不发虚。
    const QPointF at = device.map(baseline - QPointF(kMargin, kMargin + fm.ascent()));
    p.drawImage(device.inverted().map(QPointF(std::round(at.x()), std::round(at.y()))), *found);
}

void paintScale(QPainter& p, const MapContent& c, const MapCamera& camera, double metresPerPixel) {
    const auto size = camera.size;
    const double target = metresPerPixel * 100, unit = std::pow(10., std::floor(std::log10(std::max(.001, target))));
    double distance = unit;
    for (double step : {1., 2., 5.}) if (step * unit <= target) distance = step * unit;
    const double width = distance / metresPerPixel, right = size.width() - 27, y = size.height() - 27;
    const QPolygonF bracket({QPointF(right - width, y - 5), QPointF(right - width, y), QPointF(right, y), QPointF(right, y - 5)});
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(c.colors.labelHalo, 4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPolyline(bracket);
    p.setPen(QPen(c.colors.label, 1.6, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.drawPolyline(bracket);
    p.setFont(sized(p.font(), 13, true));
    const QString text = distance >= 1000 ? QStringLiteral("%1 km").arg(distance / 1000) : QStringLiteral("%1 m").arg(distance);
    keptHaloText(p, QPointF(right - width / 2 - QFontMetricsF(p.font()).horizontalAdvance(text) / 2, y - 8), text, c.colors.label, c.colors.labelHalo);
    p.setFont(sized(p.font(), 11, false));
    const auto& info = c.map->info();
    const QString source = camera.pitch < 1 || info.buildings3dAttribution.isEmpty() ? info.attribution : info.attribution + QStringLiteral(" · ") + info.buildings3dAttribution;
    keptHaloText(p, QPointF(right - QFontMetricsF(p.font()).horizontalAdvance(source), size.height() - 7), source, c.colors.label, c.colors.labelHalo);
    p.setFont(QFont());
}

void paintLegend(QPainter& p, const MapContent& c, QSize size) {
    // Marker kinds: 0 line, 1 dot, 2 ring.
    QVector<std::tuple<QColor, QString, int>> rows;
    if (!c.track.isEmpty()) rows.append({c.colors.track, QStringLiteral("轨迹点（%1 个）").arg(c.track.size()), 1});
    if (c.state.matched.size() > 1) rows.append({c.colors.matched, QStringLiteral("地图匹配路径（FMM/HMM）"), 0});
    if (c.showGps && !c.gps.isEmpty())
        rows.append({c.colors.gps, c.realGps ? QStringLiteral("真实定位点（GeoClue2，最近 %1 个）").arg(c.gps.size())
                                             : QStringLiteral("GPS 模拟点（含漂移，最近 %1 个）").arg(c.gps.size()), 1});
    if (c.showGps && c.truth) rows.append({c.colors.label, QStringLiteral("模拟真实位置（可拖动）"), 2});
    if (rows.isEmpty()) return;
    p.setFont(sized(p.font(), 12, false));
    const QFontMetricsF fm(p.font());
    double y = size.height() - 66 - (rows.size() - 1) * 20.;
    for (const auto& [color, text, kind] : rows) {
        const double x = size.width() - 104 - fm.horizontalAdvance(text);
        const QPointF mark(x - 14, y - fm.ascent() / 2 + 1);
        if (kind == 1) { p.setPen(QPen(c.colors.labelHalo, 1.5)); p.setBrush(color); p.drawEllipse(mark, 5, 5); }
        else if (kind == 2) { p.setPen(QPen(color, 2)); p.setBrush(c.colors.labelHalo); p.drawEllipse(mark, 5, 5); }
        else { p.setPen(QPen(color, 4, Qt::SolidLine, Qt::RoundCap)); p.drawLine(QPointF(x - 24, mark.y()), QPointF(x - 6, mark.y())); }
        haloText(p, QPointF(x, y), text, c.colors.label, c.colors.labelHalo);
        y += 20;
    }
    p.setFont(QFont());
}

void paintPlaces(QPainter& p, const MapContent& c, const std::function<QPointF(QPointF)>& screen) {
    // POI search results: map pins (tip on the POI), then the start of each name
    // beside its pin. Names never cover another name or pin head: the selected one
    // is placed first, then nearest-first; a name tries the right side, then the
    // left, and is left out when both collide.
    const auto& pois = c.pois;
    const int selected = c.selectedPoi;
    const auto& colors = c.colors;
    QVector<QRectF> heads;
    for (int pass = 0; pass < 2; ++pass) for (int i = 0; i < pois.size(); ++i) {
        if ((i == selected) != (pass == 1)) continue;  // selected pin on top
        p.setPen(QPen(colors.labelHalo, 1.5));
        p.setBrush(i == selected ? colors.poiSelected : colors.poi);
        p.drawPath(poiPinPath(screen(pois[i].first), i == selected ? 1.3 : 1.));
    }
    for (int i = 0; i < pois.size(); ++i) {
        const double scale = i == selected ? 1.3 : 1.;
        const auto tip = screen(pois[i].first);
        heads.append(QRectF(tip.x() - 9 * scale, tip.y() - (kPoiPinHeadY + 9) * scale, 18 * scale, (kPoiPinHeadY + 9) * scale));
    }
    QVector<QRectF> names;
    QVector<int> order;
    if (selected >= 0 && selected < pois.size()) order.append(selected);
    for (int i = 0; i < pois.size(); ++i) if (i != selected) order.append(i);
    for (int i : order) {
        const double scale = i == selected ? 1.3 : 1.;
        const auto tip = screen(pois[i].first);
        p.setFont(sized(p.font(), 12, i == selected));
        const QFontMetricsF fm(p.font());
        const auto label = poiShortName(pois[i].second);
        const double w = fm.horizontalAdvance(label), h = fm.height(), baseline = tip.y() - kPoiPinHeadY * scale + fm.ascent() / 2 - 1;
        std::optional<QRectF> spot;
        for (double x : {tip.x() + 9 * scale + 3, tip.x() - 9 * scale - 3 - w}) {
            const QRectF box(x - 2, baseline - fm.ascent() - 2, w + 4, h + 4);
            bool free = std::none_of(names.cbegin(), names.cend(), [&](const QRectF& r) { return r.intersects(box); });
            for (int j = 0; free && j < heads.size(); ++j) if (j != i && heads[j].intersects(box)) free = false;
            if (free) { spot = box; break; }
        }
        if (!spot) continue;
        names.append(*spot);
        haloText(p, QPointF(spot->left() + 2, baseline), label, i == selected ? colors.poiSelected : colors.poi, colors.labelHalo);
    }
    p.setFont(QFont());
}

void paintForeground(QPainter& p, const MapContent& c, const MapCamera& camera, std::optional<QPointF> markerScreen) {
    const auto& colors = c.colors;
    const auto view = camera.view;
    const auto size = camera.size;
    auto screen = [&](QPointF geo) { return camera.screen(mapProject(geo)); };
    p.setRenderHint(QPainter::Antialiasing);
    // Dashed connectors: chosen start/end -> the road node the route was snapped to.
    if (c.state.route.size() >= 2 && !c.vehicle) {
        p.setPen(QPen(c.routeColour.value_or(colors.route), 2, Qt::DashLine, Qt::RoundCap));
        auto connector = [&](std::optional<QPointF> picked, QPointF snapped) {
            if (!picked) return;
            const QPointF a = screen(*picked), b = screen(snapped);
            const QLineF line(a, b);
            if (line.length() <= 12) return;  // inside the endpoint marker
            p.drawLine(line.pointAt(10 / line.length()), b);
        };
        if (!c.driven) connector(c.start, c.state.route.front());  // the driven part is not drawn either
        connector(c.end, c.state.route.back());
    }
    const auto center = mapUnproject(view.center());
    const double metresPerPixel = view.width() / size.width() * std::cos(center.y() * kPi / 180.);
    if (c.showGps) drawGpsCloud(p, c.gps, screen, metresPerPixel, colors.gps, markerScreen, size);
    // My location: a system fix with its accuracy circle; an IP fix is the route start, drawn without a range.
    if (c.mine && !markerScreen) {
        const auto at = screen(c.mine->geo);
        const double r = metresPerPixel > 0 ? c.mine->accuracyM / metresPerPixel : 0;
        if (r >= 28) {
            QColor fill = colors.position, edge = colors.position;
            fill.setAlpha(26);
            edge.setAlpha(110);
            p.setPen(QPen(edge, 1.2));
            p.setBrush(fill);
            p.drawEllipse(at, r, r);
        }
    }
    // Simulated true position: hollow ring, joined to the matched vehicle by a dotted line.
    // Hidden while it sits on the vehicle icon, so the heading arrow stays visible.
    if (c.showGps && c.truth && !(markerScreen && QLineF(screen(*c.truth), *markerScreen).length() < 14)) {
        const auto t = screen(*c.truth);
        if (markerScreen && QLineF(t, *markerScreen).length() > 20) {
            QColor link = colors.label;
            link.setAlpha(150);
            p.setPen(QPen(link, 1.5, Qt::DotLine, Qt::RoundCap));
            const QLineF line(t, *markerScreen);
            const double end = c.vehicle ? 22 : 0;  // up to the edge of the 3D icon
            if (line.length() > end + 9) p.drawLine(line.pointAt(9 / line.length()), line.pointAt(1 - end / line.length()));
        }
        p.setPen(QPen(colors.label, 2.5));
        p.setBrush(QColor(255, 255, 255, 200));
        p.drawEllipse(t, 7, 7);
        p.setPen(Qt::NoPen);
        p.setBrush(colors.label);
        p.drawEllipse(t, 2, 2);
    }
    paintPlaces(p, c, screen);
    // Track points: numbered dots on top of the matched path.
    for (int i = 0; i < c.track.size(); ++i) {
        const auto at = screen(c.track[i]);
        const QString number = QString::number(i + 1);
        const double r = number.size() > 2 ? 11 : 9;
        p.setPen(QPen(colors.labelHalo, 1.5));
        p.setBrush(colors.track);
        p.drawEllipse(at, r, r);
        p.setFont(sized(p.font(), number.size() > 2 ? 9 : 11, true));
        p.setPen(colors.land);
        p.drawText(QRectF(at.x() - r, at.y() - r, 2 * r, 2 * r), Qt::AlignCenter, number);
    }
    p.setFont(QFont());
    routeBubbles(p, c, camera);
    if (c.picking) {
        // 选点：旗标固定在屏幕上，下面一个十字准星。
        const QPointF at = *c.picking;
        p.setPen(QPen(QColor(c.ui.primary), 1.8));
        p.setBrush(QColor(255, 255, 255, 60));
        p.drawEllipse(at, 21, 21);
        for (const QPointF& d : {QPointF(1, 0), QPointF(-1, 0), QPointF(0, 1), QPointF(0, -1)}) p.drawLine(at + d * 6, at + d * 28);
        renderer::MapScene flag;
        flag.logicalSize = size;
        flag.markers.append({"picking", at, renderer::MarkerKind::End, QColor(c.ui.pin), "B", 12, 20});
        renderer::LinuxRenderer::paintOverlays(p, flag, nullptr);
        nameBubble(p, at, 66, QStringLiteral("拖动地图，松开选点"), size, c.ui, c.dark);
    } else if (c.end && !c.endName.isEmpty()) nameBubble(p, screen(*c.end), 66, c.endName, size, c.ui, c.dark);
    p.setFont(QFont());
    paintLegend(p, c, size);
    paintScale(p, c, camera, metresPerPixel);
}
}  // namespace

QVector<renderer::MapMarker> sceneMarkers(const MapContent& c, const MapCamera& camera, std::optional<QPointF>& vehicleScreen) {
    QVector<renderer::MapMarker> markers;
    const auto& map = c.map;
    const auto& colors = c.colors;
    const auto screen = [&](QPointF geo) { return camera.screen(mapProject(geo)); };
    const auto position = [&](const QString& id, QPointF at, double radius, double heading, double tilt) {
        markers.append({id, at, renderer::MarkerKind::CurrentPosition, colors.position, QString(), radius, 30, heading, tilt});
    };
    const bool driving = map && c.navigation && c.navigation->currentPosition && c.navigation->currentPosition->coordinate.crs == contracts::CoordinateSystem::WGS84;
    // A start set by 定位到我的位置 is drawn as the position icon instead of the ring.
    if (map && c.start && !c.startIsMine && !driving) markers.append({"start", screen(*c.start), renderer::MarkerKind::Start, colors.position, "A", 10, 20});
    if (map && c.end && !c.picking) markers.append({"end", screen(*c.end), renderer::MarkerKind::End, QColor(c.ui.pin), "B", 12, 21});
    if (map && !driving && (c.mine || (c.startIsMine && c.start))) position("my-position", screen(c.mine ? c.mine->geo : *c.start), 12, -camera.bearing, camera.pitch);
    if (driving) {
        const auto& at = c.navigation->currentPosition->coordinate;
        vehicleScreen = c.vehicle ? camera.screen(c.vehicle->world) : screen({at.longitudeDeg, at.latitudeDeg});
        const double bearing = c.vehicle ? c.vehicle->bearing : c.navigation->currentPosition->bearingDeg.value_or(0.0);
        position("current-position", *vehicleScreen, c.vehicle ? 22 : 13, bearing - camera.bearing, camera.pitch * .55);
    }
    return markers;
}

namespace {
renderer::MapScene buildScene(const MapContent& c, const MapCamera& camera, std::optional<QPointF>& markerScreen) {
    const auto& state = c.state;
    const auto& map = c.map;
    const auto& colors = c.colors;
    renderer::MapScene scene;
    scene.logicalSize = camera.size;
    scene.source = renderer::MapSource::Real;
    scene.dataVersion = map ? map->info().version : "empty";
    scene.darkMode = c.dark;
    auto screen = [&](QPointF geo) { return camera.screen(mapProject(geo)); };
    auto line = [&](const QVector<QPointF>& points, const QString& id, QColor color, double width, int z, QColor casing = {}, bool arrows = false) {
        if (!map || points.size() < 2) return;
        renderer::RouteLine route;
        route.id = id;
        route.source = renderer::MapSource::Real;
        route.dataVersion = scene.dataVersion;
        route.color = color;
        route.width = width;
        route.zOrder = z;
        route.casing = casing;
        route.arrows = arrows;
        // Points closer than half a pixel add work but nothing visible.
        auto add = [&](auto&& at, int count) {
            route.points.clear();
            route.points.reserve(count);
            for (int i = 0; i < count; ++i) {
                const QPointF p = at(i);
                if (route.points.isEmpty() || i == count - 1 || QLineF(route.points.back(), p).length() >= .5) route.points.append(p);
            }
            if (route.points.size() >= 2) scene.routes.append(route);
        };
        if (camera.flat()) { add([&](int i) { return screen(points[i]); }, int(points.size())); return; }
        // Tilted: the parts of the line in front of the eye.
        QVector<QPointF> world;
        world.reserve(points.size());
        for (const auto& geo : points) world.append(mapProject(geo));
        const auto parts = camera.screenLine(world);
        for (int k = 0; k < parts.size(); ++k) {
            route.id = k ? id + QString("-%1").arg(k) : id;
            add([&](int i) { return parts[k][i]; }, int(parts[k].size()));
        }
    };
    // Track points set on the map are drawn below as a 3 px line with numbered
    // dots; a CSV trajectory (different points) keeps the thin observation line.
    // While simulated GPS dots are shown they already represent the observations.
    if (state.observations != c.track && c.gps.isEmpty()) line(state.observations, "trajectory", colors.track, 2, 10);
    line(c.track, "trackPoints", colors.track, 3, 11);
    for (int i = 0; i < c.others.size(); ++i)
        line(c.others[i].points, QStringLiteral("other%1").arg(i), c.others[i].colour, 5, 11, c.dark ? QColor(8, 20, 32, 200) : QColor(255, 255, 255, 220));
    // While navigating only the part still ahead is drawn. Tilted: see paintGroundRoute().
    const QColor route = c.routeColour.value_or(colors.route);
    if (camera.flat()) line(c.driven ? routeAhead(state.route, *c.driven) : state.route, "astar", route, 9, 12, route.darker(c.dark ? 230 : 132), true);
    line(state.matched, "fmm", colors.matched, 5, 14);
    scene.markers = sceneMarkers(c, camera, markerScreen);
    return scene;
}
}  // namespace

Prepared drawFrame(const MapContent& c, quint64 roadsRevision, QRectF view, QSize size, const QImage& cache, const QString& key,
                   const QImage& previousTile, const QString& previousTileKey, const QImage& pyramidBase, QRectF pyramidView) {
    QElapsedTimer timer;
    timer.start();
    Prepared out;
    std::optional<QPointF> markerScreen;
    const MapCamera camera{view, size};
    auto scene = buildScene(c, camera, markerScreen);
    const auto tileKey = scene.dataVersion + QString("/%1/%2/%3/%4/%5/%6/%7x%8")
        .arg(roadsRevision).arg(view.left(), 0, 'g', 17).arg(view.top(), 0, 'g', 17)
        .arg(view.width(), 0, 'g', 17).arg(view.height(), 0, 'g', 17).arg(c.colors.land.name()).arg(size.width()).arg(size.height());
    out.tile = previousTileKey == tileKey && previousTile.size() == size ? previousTile
                                                                         : reprojectMapFrame(pyramidBase, pyramidView, view, size, c.colors.land);
    out.tileKey = tileKey;
    scene.tiles.append({tileKey, QRectF(QPointF(), size), out.tile, 0, tileKey, renderer::MapSource::Real});
    out.render = renderer::LinuxRenderer::render(scene, nullptr, size, renderer::RenderMode::CachedBase, 0, cache, key);
    if (!out.render.frame.isNull() && c.map) { QPainter p(&out.render.frame); paintForeground(p, c, camera, markerScreen); }
    out.totalMs = timer.nsecsElapsed() / 1e6;
    return out;
}

void paintMap(QPainter& p, const MapContent& c, const QImage& base, QRectF baseView, const MapCamera& camera, SceneLabels& labels, double now) {
    const auto view = camera.view;
    const auto size = camera.size;
    if (camera.flat()) p.fillRect(QRectF(QPointF(), size), c.colors.land);
    if (!c.map) return;
    if (camera.flat() && !base.isNull() && baseView.isValid()) p.drawImage(mapFrameTargetRect(baseView, view, size), base);
    if (!camera.flat()) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing);
        paintGroundRoute(p, c, camera);
        // 远处渐渐融入天色。
        const double depth = size.height() * .3 * std::clamp((camera.pitch - 20) / 30, 0., 1.);
        if (depth > 1) {
            QLinearGradient haze(0, 0, 0, depth);
            QColor from = c.colors.haze, to = from;
            from.setAlpha(235);
            to.setAlpha(0);
            haze.setColorAt(0, from);
            haze.setColorAt(1, to);
            p.fillRect(QRectF(0, 0, size.width(), depth), haze);
        }
        p.restore();
    }
    std::optional<QPointF> markerScreen;
    const auto scene = buildScene(c, camera, markerScreen);
    renderer::LinuxRenderer::paintOverlays(p, scene, nullptr);
    if (!camera.flat()) {
        QVector<QRectF> blocked = c.covered;
        for (const auto& marker : scene.markers) { const double r = marker.radius + 4; blocked.append(QRectF(marker.position - QPointF(r, r), QSizeF(2 * r, 2 * r))); }
        blocked.append(QRectF(size.width() - 420, size.height() - 60, 420, 60));  // scale bar with attribution
        labels.setColors(c.colors);
        labels.setBuildingNames(!c.vehicle);
        labels.paint(p, camera, blocked, now);
    }
    paintForeground(p, c, camera, markerScreen);
}
}  // namespace p1::ui
