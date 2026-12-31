#include "pal/linux/renderer/GpuSupport.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

namespace p1::renderer {
namespace {

GpuInfo probe() {
    GpuInfo info;
    const QByteArray setting = qgetenv("P1_MAP_GPU").trimmed().toLower();
    if (setting == "off" || setting == "0") {
        info.openGl = false;
        info.reason = QStringLiteral("已由 P1_MAP_GPU 关闭");
        return info;
    }
    const bool acceptSoftware = setting == "software";
    if (!acceptSoftware && !gpuDevicePresent()) {
        info.reason = QStringLiteral("未检测到 GPU");
        return info;
    }
    // Platforms without windows on a screen have no usable OpenGL widgets.
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen") || platform.startsWith(QLatin1String("minimal"))) {
        info.reason = QStringLiteral("当前显示方式不支持 OpenGL");
        return info;
    }
    QOpenGLContext context;
    QOffscreenSurface surface;
    bool current = false;
    if (context.create()) {
        surface.setFormat(context.format());
        surface.create();
        current = surface.isValid() && context.makeCurrent(&surface);
    }
    if (!current) {
        info.reason = QStringLiteral("OpenGL 无法启动");
        return info;
    }
    const auto* name = reinterpret_cast<const char*>(context.functions()->glGetString(GL_RENDERER));
    info.renderer = QString::fromLatin1(name ? name : "");
    context.doneCurrent();
    info.software = info.renderer.isEmpty() || isSoftwareRenderer(info.renderer);
    info.available = !info.software || acceptSoftware;
    if (!info.available) info.reason = QStringLiteral("未检测到 GPU");
    return info;
}

} // namespace

bool gpuDevicePresent(const QString& deviceDirectory) {
    const QDir devices(deviceDirectory);
    if (!QDir(devices.filePath(QStringLiteral("dri")))
             .entryList({QStringLiteral("renderD*")}, QDir::System | QDir::Files)
             .isEmpty()) {
        return true;
    }
    return QFileInfo::exists(devices.filePath(QStringLiteral("nvidia0"))) ||
           QFileInfo::exists(devices.filePath(QStringLiteral("dxg")));
}

bool isSoftwareRenderer(const QString& glRenderer) {
    for (const char* name : {"llvmpipe", "softpipe", "swrast", "swiftshader", "software", "lavapipe",
                             "basic render"}) {
        if (glRenderer.contains(QLatin1String(name), Qt::CaseInsensitive)) return true;
    }
    return false;
}

const GpuInfo& gpuInfo() {
    static const GpuInfo info = probe();
    return info;
}

} // namespace p1::renderer
