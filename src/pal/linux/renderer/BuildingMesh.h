#pragma once
#include <QPointF>
#include <QVector>
#include <cstdint>
#include <vector>

namespace p1::renderer {
// One building of a tile. Rings are world metres relative to the tile origin,
// closed or open, in any direction; heights are metres above the ground.
struct BuildingShape {
    QVector<QPointF> outer;
    QVector<QVector<QPointF>> holes;
    float height = 0, base = 0;
};
// x, y in kMeshUnit steps from the tile origin; z in decimetres.
struct MeshVertex { std::int16_t x, y; std::uint16_t z; std::uint8_t shade, pad; };
static_assert(sizeof(MeshVertex) == 8);
inline constexpr double kMeshUnit = .05;      // metres; tiles reach +-1638 m
inline constexpr std::uint8_t kRoofShade = 255;
inline constexpr float kBaseShade = .82f;     // walls darken towards the ground

// Every wall and roof of a tile (DEC-20261223-1-buildings-3d-01).
struct BuildingMesh {
    std::vector<MeshVertex> vertices;
    std::vector<std::uint32_t> indices;
    int buildings = 0;
    qint64 bytes() const {
        return qint64(vertices.size() * sizeof(MeshVertex) + indices.size() * sizeof(std::uint32_t));
    }
    qint64 triangles() const { return qint64(indices.size() / 3); }
};

// simplify: the level for tiles far from the eye. Outlines lose detail below kLodTolerance
// and small low buildings are left out.
inline constexpr double kLodTolerance = 1.5;  // world metres
BuildingMesh buildMesh(const QVector<BuildingShape>& buildings, bool simplify);
}
