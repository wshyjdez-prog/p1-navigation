#pragma once
#include "pal/linux/renderer/BuildingMesh.h"
#include "pal/linux/renderer/MapCamera.h"
#include <QColor>
#include <QImage>
#include <memory>
#include <optional>

namespace p1::renderer {
// A mesh to draw; `origin` is its tile origin in world metres.
struct BuildingTile {
    quint64 key = 0;
    QPointF origin;
    std::shared_ptr<const BuildingMesh> mesh;
};
struct GroundScene {
    QImage image;       // north-up base map
    QRectF view;        // world area it covers
    QColor land;        // where there is no image
    QColor wallDark, wallLight, roof;
    double metresPerUnit = 1; // ground metres of one world metre here (cos latitude)
    QVector<BuildingTile> tiles;
    // Navigation: tall buildings around this place let the road show through.
    std::optional<QPointF> clearAround;
};
struct BuildingFrameStats {
    int tiles = 0, buildings = 0, uploads = 0;
    qint64 triangles = 0, gpuBytes = 0;
};
// Draws the tilted map: the base map as the ground, buildings on it. Every call
// needs the OpenGL context the layer was first used with to be current.
class BuildingLayer {
public:
    BuildingLayer();
    ~BuildingLayer();
    BuildingLayer(const BuildingLayer&) = delete;
    BuildingLayer& operator=(const BuildingLayer&) = delete;

    // framebufferSize: real pixels. Leaves depth test, blending and bindings off,
    // ready for a QPainter. False when the shaders cannot be built.
    bool draw(const MapCamera& camera, const GroundScene& scene, QSize framebufferSize);
    void release();
    const BuildingFrameStats& stats() const { return stats_; }
    QString error() const { return error_; }

private:
    struct Private;
    std::unique_ptr<Private> d_;
    BuildingFrameStats stats_;
    QString error_;
};
}
