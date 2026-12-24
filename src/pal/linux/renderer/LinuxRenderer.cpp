#include "pal/linux/renderer/LinuxRenderer.h"
#include "pal/linux/renderer/ArrowMark.h"

#include <QElapsedTimer>
#include <QFont>
#include <QFontMetrics>
#include <QFuture>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>
#include <utility>

namespace p1::renderer {
namespace {

QColor markerColor(const MapMarker& marker) {
    return marker.color.isValid() ? marker.color : QColor(QStringLiteral("#4335BC"));
}

template <typename Items, typename Less>
QVector<int> sortedIndices(const Items& items, Less less) {
    QVector<int> indices(items.size());
    std::iota(indices.begin(), indices.end(), 0);
    std::sort(indices.begin(), indices.end(), [&](int left, int right) {
        return less(items[left], items[right]);
    });
    return indices;
}

void drawBase(QImage& image, const MapScene& scene) {
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.fillRect(image.rect(), QColor(QStringLiteral("#EEF2EA")));
    painter.scale(
        image.width() / scene.logicalSize.width(),
        image.height() / scene.logicalSize.height());

    // Navit graphics keeps a sorted display list and starts drawing only after
    // the frame is prepared. Sort lightweight indices so image payloads remain
    // implicitly shared instead of copying tile containers each frame.
    const auto order = sortedIndices(scene.tiles, [](const MapTile& left, const MapTile& right) {
        if (left.zOrder != right.zOrder) return left.zOrder < right.zOrder;
        return left.id < right.id;
    });
    const QRectF logicalRect(QPointF(), scene.logicalSize);
    for (const int index : order) {
        const auto& tile = scene.tiles[index];
        if (!tile.target.intersects(logicalRect)) continue;
        painter.drawImage(tile.target, tile.image);
    }
}

// 沿折线每隔一段画一个指向行进方向的 “>”。
void drawRouteArrows(QPainter& painter, const QVector<QPointF>& points, qreal width, const QRectF& visible) {
    constexpr double spacing = 64;
    const double size = width * .24;
    painter.setPen(QPen(QColor(255, 255, 255, 235), std::max(1.4, width * .17), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    double next = spacing * .6;
    for (int i = 1; i < points.size(); ++i) {
        const QLineF part(points[i - 1], points[i]);
        const double length = part.length();
        if (length <= 0) continue;
        for (; next <= length; next += spacing) {
            const QPointF at = part.pointAt(next / length), along = (part.p2() - part.p1()) / length * size, side(-along.y(), along.x());
            if (visible.contains(at)) painter.drawPolyline(QPolygonF({at - along * .7 - side, at + along * .7, at - along * .7 + side}));
        }
        next -= length;
    }
}

void drawFlagPin(QPainter& painter, QPointF tip, double scale, const QColor& color) {
    painter.save();
    painter.translate(tip);
    painter.scale(scale, scale);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(20, 40, 60, 46));
    painter.drawEllipse(QPointF(0, 0), 7, 3);
    QPainterPath pin(QPointF(0, 0));
    pin.lineTo(-8, -10);
    pin.lineTo(-14, -10);
    pin.quadTo(-17, -10, -17, -13);
    pin.lineTo(-17, -36);
    pin.quadTo(-17, -40, -13, -40);
    pin.lineTo(12, -40);
    pin.lineTo(17, -35);
    pin.lineTo(17, -13);
    pin.quadTo(17, -10, 14, -10);
    pin.lineTo(8, -10);
    pin.closeSubpath();
    painter.setPen(QPen(Qt::white, 1.6));
    painter.setBrush(color);
    painter.drawPath(pin);
    painter.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawLine(QPointF(-7, -33), QPointF(-7, -16));
    painter.drawPolyline(QPolygonF({{-7, -33}, {8, -33}, {5, -28.5}, {8, -24}, {-7, -24}}));
    painter.restore();
}

void drawNavigationOverlay(QPainter& painter,
                           const MapScene& scene,
                           const contracts::NavigationSnapshot* navigation) {
    if (!navigation) return;
    const QColor cardBackground = scene.darkMode ? QColor(36, 34, 50, 244)
                                                 : QColor(255, 255, 255, 236);
    const QColor primaryText = scene.darkMode ? QColor(QStringLiteral("#F4F0FA"))
                                              : QColor(QStringLiteral("#202335"));
    const QColor secondaryText = scene.darkMode ? QColor(QStringLiteral("#C5BED2"))
                                                : QColor(QStringLiteral("#625C73"));

    const qreal width = scene.logicalSize.width();
    QFont titleFont = painter.font();
    titleFont.setPixelSize(18);
    titleFont.setBold(true);
    QFont bodyFont = painter.font();
    bodyFont.setPixelSize(13);

    if (navigation->guidance) {
        // The top-left map menu occupies 16..72 px. Put guidance below it so
        // both remain readable instead of layering two cards on top of each other.
        const QRectF card(24, 84, qMin<qreal>(360, width - 48), 116);
        painter.setPen(QPen(scene.darkMode ? QColor("#494056")
                                           : QColor(67, 53, 188, 70), 1));
        painter.setBrush(cardBackground);
        painter.drawRoundedRect(card, 14, 14);
        painter.setFont(titleFont);
        painter.setPen(primaryText);
        painter.drawText(card.adjusted(18, 12, -18, -64),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         navigation->guidance->text);
        painter.setFont(bodyFont);
        painter.setPen(secondaryText);
        const QString distance = navigation->remainingDistanceM
            ? (*navigation->remainingDistanceM >= 1000.0
                   ? QStringLiteral("剩余 %1 km").arg(*navigation->remainingDistanceM / 1000.0, 0, 'f', 1)
                   : QStringLiteral("剩余 %1 m").arg(*navigation->remainingDistanceM, 0, 'f', 0))
            : QStringLiteral("剩余距离 --");
        const QString duration = navigation->remainingDurationSec
            ? QStringLiteral("预计 %1 min").arg(*navigation->remainingDurationSec / 60.0, 0, 'f', 0)
            : QStringLiteral("预计时间 --");
        painter.drawText(card.adjusted(18, 58, -18, -34),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         distance + QStringLiteral("   ·   ") + duration);
        const QString speed = navigation->currentPosition && navigation->currentPosition->speedMps
            ? QStringLiteral("速度 %1 km/h").arg(*navigation->currentPosition->speedMps * 3.6, 0, 'f', 0)
            : QStringLiteral("速度 --");
        const QString source = navigation->source == contracts::SourceKind::Mock
            ? QStringLiteral("模拟导航")
            : QStringLiteral("实时导航");
        const QString state = navigation->status == contracts::NavigationStatus::Arrived
            ? QStringLiteral("已到达")
            : navigation->paused ? QStringLiteral("已暂停") : source;
        painter.drawText(card.adjusted(18, 82, -18, -10),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         speed + QStringLiteral("   ·   ") + state);
    }
}

void drawOverlays(QPainter& painter,
                  const MapScene& scene,
                  const contracts::NavigationSnapshot* navigation) {
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    painter.scale(
        painter.device()->width() / scene.logicalSize.width(),
        painter.device()->height() / scene.logicalSize.height());
    const QRectF sceneRect(QPointF(), scene.logicalSize);

    const auto routeOrder = sortedIndices(scene.routes, [](const RouteLine& left, const RouteLine& right) {
        if (left.zOrder != right.zOrder) return left.zOrder < right.zOrder;
        return left.id < right.id;
    });
    for (const int routeIndex : routeOrder) {
        const auto& route = scene.routes[routeIndex];
        QPainterPath path(route.points.first());
        for (int index = 1; index < route.points.size(); ++index) {
            path.lineTo(route.points[index]);
        }
        if (!path.controlPointRect()
                 .adjusted(-route.width - 4, -route.width - 4,
                           route.width + 4, route.width + 4)
                 .intersects(sceneRect)) {
            continue;
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(route.casing.isValid() ? route.casing : QColor(255, 255, 255, 210), route.width + 3,
                            Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
        painter.setPen(QPen(route.color, route.width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(path);
        if (route.arrows) drawRouteArrows(painter, route.points, route.width, sceneRect);
    }

    const auto markerOrder = sortedIndices(scene.markers, [](const MapMarker& left, const MapMarker& right) {
        if (left.zOrder != right.zOrder) return left.zOrder < right.zOrder;
        return left.id < right.id;
    });
    QFont markerFont = painter.font();
    markerFont.setPixelSize(12);
    markerFont.setBold(true);
    painter.setFont(markerFont);
    for (const int markerIndex : markerOrder) {
        const auto& marker = scene.markers[markerIndex];
        // Keep a conservative margin for the full marker and the optional
        // 160 px label, so a partially visible label is never culled.
        if (!QRectF(marker.position, QSizeF())
                 .adjusted(-marker.radius * 3 - 10, -marker.radius - 32,
                           marker.radius * 3 + 170, marker.radius * 4 + 32)
                 .intersects(sceneRect)) {
            continue;
        }
        if (marker.kind == MarkerKind::CurrentPosition) {
            painter.save();
            painter.translate(marker.position);
            if (marker.tiltDeg != 0) painter.scale(1, std::cos(marker.tiltDeg * std::acos(-1.0) / 180));
            // 光晕、双色箭头：左半亮、右半深。
            const QColor color = markerColor(marker);
            QColor halo = color;
            painter.setPen(Qt::NoPen);
            halo.setAlpha(26);
            painter.setBrush(halo);
            painter.drawEllipse(QPointF(), marker.radius * 2.5, marker.radius * 2.5);
            halo.setAlpha(46);
            painter.setBrush(halo);
            painter.drawEllipse(QPointF(), marker.radius * 1.55, marker.radius * 1.55);
            painter.rotate(marker.headingDeg);
            paintArrowMark(painter, QPointF(), marker.radius * 2.6, color.lighter(142), color, Qt::white, std::max<qreal>(4, marker.radius * .42));
            painter.restore();
            continue;
        }
        if (marker.kind == MarkerKind::End) {
            drawFlagPin(painter, marker.position, marker.radius / 10, markerColor(marker));
        } else if (marker.kind == MarkerKind::Start) {
            painter.setPen(QPen(Qt::white, 3));
            painter.setBrush(markerColor(marker));
            painter.drawEllipse(marker.position, marker.radius, marker.radius);
            painter.setPen(Qt::NoPen);
            painter.setBrush(Qt::white);
            painter.drawEllipse(marker.position, marker.radius * .45, marker.radius * .45);
        } else {
            painter.setPen(QPen(Qt::white, 3));
            painter.setBrush(markerColor(marker));
            painter.drawEllipse(marker.position, marker.radius, marker.radius);
        }
        if (marker.label == "A" || marker.label == "B") continue;
        if (!marker.label.isEmpty()) {
            const QRectF labelRect(marker.position.x() + marker.radius + 6,
                                   marker.position.y() - 26,
                                   160,
                                   22);
            painter.setPen(QColor(QStringLiteral("#202335")));
            painter.drawText(labelRect, Qt::AlignLeft | Qt::AlignVCenter, marker.label);
        }
    }

    drawNavigationOverlay(painter, scene, navigation);
}

} // namespace

const char* toString(RenderMode mode) {
    return mode == RenderMode::CachedBase ? "cached-base" : "immediate";
}

void LinuxRenderer::paintOverlays(QPainter& painter, const MapScene& scene,
                                  const contracts::NavigationSnapshot* navigation) {
    painter.save();
    drawOverlays(painter, scene, navigation);
    painter.restore();
}

LinuxRenderer::LinuxRenderer(QObject* parent)
    : QObject(parent),
      watcher_(new QFutureWatcher<RenderResult>(this)) {
    qRegisterMetaType<RenderStats>("p1::renderer::RenderStats");
    pool_.setMaxThreadCount(1);
    connect(watcher_, &QFutureWatcher<RenderResult>::finished,
            this, &LinuxRenderer::finishRequest);
}

LinuxRenderer::~LinuxRenderer() {
    if (watcher_) watcher_->disconnect(this);
    pool_.clear();
    pool_.waitForDone();
}

void LinuxRenderer::setMode(RenderMode mode) {
    mode_ = mode;
}

void LinuxRenderer::requestRender(
    const MapScene& scene,
    const std::optional<contracts::NavigationSnapshot>& navigation,
    const QSize& outputSize) {
    const auto validation = validateScene(scene, outputSize);
    if (!validation.valid) {
        emit errorOccurred(validation.error);
        return;
    }

    Request request{++nextRequestId_, scene, navigation, outputSize};
    latestRequestId_ = request.id;
    if (busy_) {
        pending_ = std::move(request);
        return;
    }
    startRequest(std::move(request));
}

void LinuxRenderer::startRequest(Request request) {
    busy_ = true;
    const QImage cachedBase = cachedBase_;
    const QString cachedKey = cachedBaseKey_;
    const RenderMode requestedMode = mode_;
    watcher_->setFuture(QtConcurrent::run(
        &pool_,
        [scene = std::move(request.scene),
         navigation = request.navigation,
         outputSize = request.outputSize,
         requestedMode,
         requestId = request.id,
         cachedBase,
         cachedKey]() {
            return LinuxRenderer::render(
                scene,
                navigation ? &*navigation : nullptr,
                outputSize,
                requestedMode,
                requestId,
                cachedBase,
                cachedKey);
        }));
}

void LinuxRenderer::finishRequest() {
    RenderResult result;
    try {
        result = watcher_->result();
    } catch (const std::exception& error) {
        emit errorOccurred(QString::fromUtf8(error.what()));
    } catch (...) {
        emit errorOccurred(QStringLiteral("地图渲染发生未知异常"));
    }

    if (result.stats.requestId != 0 &&
        result.stats.requestId == latestRequestId_ &&
        !result.frame.isNull()) {
        if (result.stats.mode == RenderMode::CachedBase) {
            cachedBase_ = result.baseCache;
            cachedBaseKey_ = result.baseCacheKey;
        }
        emit frameReady(result.frame, result.stats);
    }

    busy_ = false;
    if (pending_) {
        Request next = std::move(*pending_);
        pending_.reset();
        startRequest(std::move(next));
    }
}

RenderResult LinuxRenderer::render(
    const MapScene& scene,
    const contracts::NavigationSnapshot* navigation,
    const QSize& outputSize,
    RenderMode mode,
    quint64 requestId,
    const QImage& cachedBase,
    const QString& cachedKey) {
    QElapsedTimer timer;
    timer.start();
    const auto validation = validateScene(scene, outputSize);
    if (!validation.valid) {
        RenderResult invalid;
        invalid.error = validation.error;
        invalid.stats.requestId = requestId;
        invalid.stats.mode = mode;
        invalid.stats.outputSize = outputSize;
        return invalid;
    }

    const QString key = baseCacheKey(scene, outputSize);
    bool cacheHit = false;
    QImage base;
    if (mode == RenderMode::CachedBase &&
        !cachedBase.isNull() &&
        cachedBase.size() == outputSize &&
        cachedKey == key) {
        base = cachedBase;
        cacheHit = true;
    } else {
        base = QImage(outputSize, QImage::Format_ARGB32_Premultiplied);
        base.fill(Qt::transparent);
        drawBase(base, scene);
    }

    QImage frame = base.copy();
    {
        QPainter painter(&frame);
        drawOverlays(painter, scene, navigation);
    }

    RenderResult result;
    result.frame = frame;
    result.baseCache = base;
    result.baseCacheKey = key;
    result.stats.requestId = requestId;
    result.stats.mode = mode;
    result.stats.cacheHit = cacheHit;
    result.stats.tileCount = scene.tiles.size();
    result.stats.routeCount = scene.routes.size();
    result.stats.markerCount = scene.markers.size();
    result.stats.outputSize = outputSize;
    result.stats.frameBytes = frame.sizeInBytes();
    result.stats.baseCacheBytes = base.sizeInBytes();
    result.stats.elapsedUs = timer.nsecsElapsed() / 1000;
    return result;
}

} // namespace p1::renderer
