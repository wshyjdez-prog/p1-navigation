#pragma once
#include "pal/linux/renderer/BuildingLayer.h"
#include <QImage>
#include <memory>

class QOffscreenSurface;
class QOpenGLContext;
class QOpenGLFramebufferObject;

namespace p1::renderer {
// The tilted map (BuildingLayer) drawn into an image instead of an OpenGL widget.
// For machines without a GPU, where OpenGL is emulated by the CPU: an OpenGL widget
// in the window, even a hidden one, makes Qt draw the whole window with emulated
// OpenGL (first frame 165 -> 235 ms, +106 MiB). This costs nothing until it is used.
//
// GUI thread only. The context is created by the first draw().
class OffscreenGround final {
public:
    // More pixels than this are drawn at a lower resolution, for the caller to scale up.
    static constexpr qint64 kMaxPixels = 2'400'000;

    OffscreenGround();
    ~OffscreenGround();
    OffscreenGround(const OffscreenGround&) = delete;
    OffscreenGround& operator=(const OffscreenGround&) = delete;

    // `pixels`: real pixels wanted. A null image when OpenGL does not work, see error().
    QImage draw(const MapCamera& camera, const GroundScene& scene, QSize pixels);
    const BuildingFrameStats& stats() const { return layer_.stats(); }
    QString error() const { return error_; }

private:
    bool start();
    std::unique_ptr<QOffscreenSurface> surface_;
    std::unique_ptr<QOpenGLContext> context_;
    std::unique_ptr<QOpenGLFramebufferObject> smooth_, plain_; // multisampled, and what is read back
    BuildingLayer layer_;
    QString error_;
};
}
