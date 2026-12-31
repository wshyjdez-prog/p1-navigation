#include "pal/linux/renderer/OffscreenGround.h"

#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <cmath>

namespace p1::renderer {
OffscreenGround::OffscreenGround() = default;
OffscreenGround::~OffscreenGround() {
    if (!context_ || !context_->makeCurrent(surface_.get())) return;
    layer_.release();
    smooth_.reset();
    plain_.reset();
    context_->doneCurrent();
}

bool OffscreenGround::start() {
    if (context_) return context_->makeCurrent(surface_.get());
    if (!error_.isEmpty()) return false; // tried before
    auto context = std::make_unique<QOpenGLContext>();
    auto surface = std::make_unique<QOffscreenSurface>();
    if (context->create()) {
        surface->setFormat(context->format());
        surface->create();
        if (surface->isValid() && context->makeCurrent(surface.get()) && QOpenGLFramebufferObject::hasOpenGLFramebufferObjects()) {
            context_ = std::move(context);
            surface_ = std::move(surface);
            return true;
        }
    }
    error_ = QStringLiteral("OpenGL 无法启动");
    return false;
}

QImage OffscreenGround::draw(const MapCamera& camera, const GroundScene& scene, QSize pixels) {
    if (pixels.isEmpty() || !start()) return {};
    if (const double most = double(kMaxPixels) / (double(pixels.width()) * pixels.height()); most < 1)
        pixels = QSize(std::max(1, int(pixels.width() * std::sqrt(most))), std::max(1, int(pixels.height() * std::sqrt(most))));
    if (!plain_ || plain_->size() != pixels) {
        QOpenGLFramebufferObjectFormat format;
        format.setAttachment(QOpenGLFramebufferObject::Depth);
        format.setSamples(4);
        smooth_ = std::make_unique<QOpenGLFramebufferObject>(pixels, format);
        plain_ = std::make_unique<QOpenGLFramebufferObject>(pixels);
    }
    QImage image;
    if (!smooth_->isValid() || !plain_->isValid() || !smooth_->bind()) error_ = QStringLiteral("OpenGL 无法建立画面");
    else if (!layer_.draw(camera, scene, pixels)) error_ = layer_.error();
    else {
        QOpenGLFramebufferObject::blitFramebuffer(plain_.get(), smooth_.get());
        // Nothing shows through the ground; without alpha the painter copies faster.
        image = plain_->toImage();
        image.reinterpretAsFormat(QImage::Format_RGB32);
    }
    smooth_->release();
    context_->doneCurrent();
    return image;
}
}
