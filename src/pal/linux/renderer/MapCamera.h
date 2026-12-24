#pragma once
#include <QMatrix4x4>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QSize>
#include <algorithm>
#include <cmath>
#include <optional>

namespace p1::renderer {
// The view of the map: a north-up rectangle of world metres (Web Mercator),
// optionally tilted and turned around its centre. With pitch and bearing 0 the
// projection is exactly the flat map, so 2D and 3D share every call site.
//
// Camera space, in screen pixels at the map centre: right, forward (along the
// ground, up on the screen) and up. The eye is kEye screen heights away.
struct MapCamera {
    static constexpr double kEye = 1.5;       // about 37 degrees of vertical view
    static constexpr double kMaxPitch = 55;   // keeps the visible ground below 5 flat screens
    static constexpr double kNear = .1;       // of the eye distance

    QRectF view;
    QSize size;
    double pitch = 0;    // degrees from looking straight down
    double bearing = 0;  // degrees clockwise from north, the direction up on the screen

    bool flat() const { return pitch == 0 && bearing == 0; }
    double pixelsPerMetre() const { return size.width() / view.width(); }
    double eyeDistance() const { return kEye * size.height(); }

    // Screen position of a world point `up` world metres above the ground;
    // empty when it lies behind the eye.
    std::optional<QPointF> project(QPointF world, double up = 0) const {
        const auto c = toCamera(world, up);
        if (c.depth < kNear * eyeDistance()) return {};
        return onScreen(c);
    }
    // Always a position; points behind the eye land far below the screen.
    QPointF screen(QPointF world) const {
        if (flat())
            return {(world.x() - view.left()) / view.width() * size.width(),
                    (view.bottom() - world.y()) / view.height() * size.height()};
        auto c = toCamera(world, 0);
        c.depth = std::max(c.depth, kNear * eyeDistance());
        return onScreen(c);
    }
    // Parts of a line in front of the eye.
    QVector<QVector<QPointF>> screenLine(const QVector<QPointF>& world) const {
        QVector<QVector<QPointF>> parts;
        const double limit = kNear * eyeDistance();
        for (int i = 0; i < world.size(); ++i) {
            const auto b = toCamera(world[i], 0);
            const bool visible = b.depth >= limit;
            if (i > 0) {
                const auto a = toCamera(world[i - 1], 0);
                if ((a.depth >= limit) != visible) {
                    const double t = (limit - a.depth) / (b.depth - a.depth);
                    const QPointF cut = onScreen({a.right + t * (b.right - a.right), a.up + t * (b.up - a.up), limit});
                    if (visible) parts.append(QVector<QPointF>{cut});
                    else if (!parts.isEmpty()) parts.last().append(cut);
                }
            }
            if (!visible) continue;
            if (parts.isEmpty() || i == 0) parts.append(QVector<QPointF>());
            parts.last().append(onScreen(b));
        }
        return parts;
    }
    // Ground point under a screen position. Defined for the whole screen up to kMaxPitch.
    QPointF ground(QPointF at) const {
        if (flat())
            return {view.left() + at.x() / size.width() * view.width(),
                    view.bottom() - at.y() / size.height() * view.height()};
        const double d = eyeDistance(), p = radians(pitch), b = radians(bearing);
        const double sx = (at.x() - size.width() / 2.) / d, sy = (size.height() / 2. - at.y()) / d;
        const double forward = sy * d / std::max(.05, std::cos(p) - sy * std::sin(p));
        const double right = sx * (d + forward * std::sin(p)), s = pixelsPerMetre();
        return view.center() + QPointF(right * std::cos(b) + forward * std::sin(b),
                                       forward * std::cos(b) - right * std::sin(b)) / s;
    }
    // Ground area on screen, `margin` pixels wider than the screen on each side.
    QPolygonF footprint(double margin = 0) const {
        const double w = size.width() + margin, h = size.height() + margin;
        return QPolygonF({ground({-margin, -margin}), ground({w, -margin}), ground({w, h}), ground({-margin, h})});
    }
    // Pixels per world metre at a ground point: smaller further away.
    double pixelsPerMetreAt(QPointF world) const {
        return pixelsPerMetre() * eyeDistance() / std::max(kNear * eyeDistance(), toCamera(world, 0).depth);
    }
    // OpenGL clip matrix for world metres relative to view.center(), z up.
    QMatrix4x4 matrix() const {
        const double s = pixelsPerMetre(), d = eyeDistance(), p = radians(pitch), b = radians(bearing);
        const double sp = std::sin(p), cp = std::cos(p), sb = std::sin(b), cb = std::cos(b);
        const double far = std::max(2 * d, 1.1 * toCamera(ground({size.width() / 2., 0}), 0).depth), near = kNear * d;
        const double xx = 2 * d / size.width() * s, yy = 2 * d / size.height() * s;
        const double k = (far + near) / (far - near), t = -2 * far * near / (far - near);
        // depth = d + s * (forward * sin p - up * cos p)
        const double zx = s * sb * sp, zy = s * cb * sp, zz = -s * cp;
        return QMatrix4x4(float(xx * cb), float(-xx * sb), 0, 0,
                          float(yy * sb * cp), float(yy * cb * cp), float(yy * sp), 0,
                          float(k * zx), float(k * zy), float(k * zz), float(k * d + t),
                          float(zx), float(zy), float(zz), float(d));
    }

private:
    struct Point { double right, up, depth; };
    static double radians(double degrees) { return degrees * std::acos(-1.) / 180; }
    Point toCamera(QPointF world, double height) const {
        const double s = pixelsPerMetre(), p = radians(pitch), b = radians(bearing);
        const QPointF q = (world - view.center()) * s;
        const double right = q.x() * std::cos(b) - q.y() * std::sin(b);
        const double forward = q.x() * std::sin(b) + q.y() * std::cos(b), up = height * s;
        return {right, forward * std::cos(p) + up * std::sin(p),
                eyeDistance() + forward * std::sin(p) - up * std::cos(p)};
    }
    QPointF onScreen(const Point& c) const {
        const double k = eyeDistance() / c.depth;
        return {size.width() / 2. + c.right * k, size.height() / 2. - c.up * k};
    }
};
}
