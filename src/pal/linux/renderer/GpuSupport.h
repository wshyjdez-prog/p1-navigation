#pragma once
#include <QString>

namespace p1::renderer {

// Whether the map may be drawn with OpenGL on a real GPU.
struct GpuInfo {
    bool available = false;  // the map's GPU switch can be turned on
    bool openGl = true;      // OpenGL may be used at all, also emulated by the CPU (the 3D city)
    bool software = false;   // OpenGL works, but the CPU emulates it
    QString renderer;        // GL_RENDERER, empty when no context was created
    QString reason;          // why it is not available
};

// GUI thread only; probed once per process. Without a GPU device node no OpenGL
// context is created at all, so such machines pay nothing at startup.
// Environment P1_MAP_GPU: "off" never uses OpenGL (broken driver);
// "software" also accepts CPU emulation (functional tests, not a GPU).
const GpuInfo& gpuInfo();

// True for render nodes (/dev/dri/renderD*), the NVIDIA driver or WSL (/dev/dxg).
bool gpuDevicePresent(const QString& deviceDirectory = QStringLiteral("/dev"));
// llvmpipe, softpipe, SwiftShader and similar CPU implementations.
bool isSoftwareRenderer(const QString& glRenderer);

} // namespace p1::renderer
