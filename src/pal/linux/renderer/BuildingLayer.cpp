#include "pal/linux/renderer/BuildingLayer.h"

#include <QHash>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <cmath>
#include <cstddef>

namespace p1::renderer {
namespace {
// Plain GLSL 1.10 / ES 1.00, so desktop OpenGL and OpenGL ES 2 both take it.
const char* const kGroundVertex = R"(
attribute vec2 corner; uniform mat4 camera; uniform vec4 area; varying vec2 at;
void main() { at = vec2(corner.x, 1.0 - corner.y); gl_Position = camera * vec4(area.xy + corner * area.zw, 0.0, 1.0); })";
const char* const kGroundFragment = R"(
#ifdef GL_ES
precision mediump float;
#endif
uniform sampler2D map; varying vec2 at;
void main() { gl_FragColor = vec4(texture2D(map, at).rgb, 1.0); })";
const char* const kMeshVertex = R"(
attribute vec2 vertex; attribute float height; attribute float shade;
uniform mat4 camera; uniform vec2 origin; uniform vec2 unit; uniform vec3 clearing; varying float light; varying vec2 place;
void main() {
    vec2 at = origin + vertex * unit.x; light = shade;
    // Metres above the ground and metres ahead of the vehicle.
    place = vec2(height * 0.1, dot(at, clearing.xy) - clearing.z);
    gl_Position = camera * vec4(at, height * unit.y, 1.0);
})";
const char* const kBuildingFragment = R"(
#ifdef GL_ES
precision mediump float;
#endif
uniform vec3 wallDark; uniform vec3 wallLight; uniform vec3 roof; uniform float fade; varying float light; varying vec2 place;
void main() {
    float seen = 1.0 - fade * smoothstep(8.0, 30.0, place.x) * (1.0 - smoothstep(60.0, 260.0, place.y));
    gl_FragColor = vec4(light > 0.95 ? roof : mix(wallDark, wallLight, light / 0.75), seen);
})";
QVector3D rgb(const QColor& c) { return {float(c.redF()), float(c.greenF()), float(c.blueF())}; }
const void* offset(size_t bytes) { return reinterpret_cast<const void*>(bytes); }
constexpr float kFade = .8f; // of the opacity of tall buildings around the vehicle
constexpr qint64 kGpuBudget = 48 * 1024 * 1024; // buffers of tiles off screen are freed beyond this
}

struct BuildingLayer::Private {
    struct Buffers {
        QOpenGLBuffer vertices{QOpenGLBuffer::VertexBuffer}, indices{QOpenGLBuffer::IndexBuffer};
        std::weak_ptr<const BuildingMesh> mesh;
        int indexCount = 0, buildings = 0;
        qint64 bytes = 0, triangles = 0;
        quint64 used = 0;
    };
    QOpenGLShaderProgram ground, mesh;
    QOpenGLBuffer quad{QOpenGLBuffer::VertexBuffer};
    std::unique_ptr<QOpenGLTexture> texture;
    qint64 textureKey = 0;
    QHash<quint64, std::shared_ptr<Buffers>> tiles;
    quint64 frame = 0;
    bool ready = false;

    bool link(QOpenGLShaderProgram& program, const char* vertex, const char* fragment, QString& error) {
        if (program.addShaderFromSourceCode(QOpenGLShader::Vertex, vertex) &&
            program.addShaderFromSourceCode(QOpenGLShader::Fragment, fragment) && program.link()) return true;
        error = program.log();
        return false;
    }
    bool prepare(QString& error) {
        if (ready) return true;
        if (!error.isEmpty()) return false; // failed before
        if (!link(ground, kGroundVertex, kGroundFragment, error) || !link(mesh, kMeshVertex, kBuildingFragment, error)) {
            if (error.isEmpty()) error = QStringLiteral("OpenGL 着色器无法编译");
            return false;
        }
        const float corners[] = {0, 0, 1, 0, 0, 1, 1, 1};
        quad.create(); quad.bind(); quad.allocate(corners, sizeof(corners)); quad.release();
        return ready = true;
    }
    Buffers& upload(const BuildingTile& tile, BuildingFrameStats& stats) {
        auto& slot = tiles[tile.key];
        if (!slot || slot->mesh.lock() != tile.mesh) {
            slot = std::make_shared<Buffers>();
            const auto& m = *tile.mesh;
            auto fill = [](QOpenGLBuffer& buffer, const auto& data) {
                if (data.empty()) return;
                buffer.create(); buffer.bind();
                buffer.allocate(data.data(), int(data.size() * sizeof(data[0])));
                buffer.release();
            };
            fill(slot->vertices, m.vertices); fill(slot->indices, m.indices);
            slot->mesh = tile.mesh; slot->indexCount = int(m.indices.size());
            slot->buildings = m.buildings; slot->bytes = m.bytes(); slot->triangles = m.triangles();
            ++stats.uploads;
        }
        slot->used = frame;
        return *slot;
    }
};

BuildingLayer::BuildingLayer() : d_(std::make_unique<Private>()) {}
BuildingLayer::~BuildingLayer() = default;

void BuildingLayer::release() {
    d_ = std::make_unique<Private>();
    stats_ = {};
    error_.clear();
}

bool BuildingLayer::draw(const MapCamera& camera, const GroundScene& scene, QSize framebufferSize) {
    stats_ = {};
    if (!d_->prepare(error_)) return false;
    auto* gl = QOpenGLContext::currentContext()->functions();
    ++d_->frame;
    gl->glViewport(0, 0, framebufferSize.width(), framebufferSize.height());
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glDisable(GL_STENCIL_TEST);
    gl->glDisable(GL_CULL_FACE);
    gl->glDisable(GL_BLEND);
    gl->glDepthMask(GL_TRUE);
    gl->glClearColor(float(scene.land.redF()), float(scene.land.greenF()), float(scene.land.blueF()), 1);
    gl->glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    gl->glDisable(GL_DEPTH_TEST);
    const auto matrix = camera.matrix();
    const QPointF centre = camera.view.center();

    if (!scene.image.isNull() && scene.view.isValid()) {
        if (!d_->texture || d_->textureKey != scene.image.cacheKey()) {
            const QSize size = scene.image.size();
            if (!d_->texture || d_->texture->width() != size.width() || d_->texture->height() != size.height()) {
                d_->texture = std::make_unique<QOpenGLTexture>(QOpenGLTexture::Target2D);
                d_->texture->setFormat(QOpenGLTexture::RGBA8_UNorm);
                d_->texture->setSize(size.width(), size.height());
                d_->texture->setMipLevels(d_->texture->maximumMipLevels());
                d_->texture->allocateStorage();
                d_->texture->setWrapMode(QOpenGLTexture::ClampToEdge);
                // Distant ground is seen at a slant: mipmaps keep it from flickering.
                d_->texture->setMinMagFilters(QOpenGLTexture::LinearMipMapLinear, QOpenGLTexture::Linear);
                if (QOpenGLContext::currentContext()->hasExtension("GL_EXT_texture_filter_anisotropic"))
                    d_->texture->setMaximumAnisotropy(4);
            }
            const QImage image = scene.image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            d_->texture->setData(QOpenGLTexture::RGBA, QOpenGLTexture::UInt8, image.constBits());
            d_->textureKey = scene.image.cacheKey();
        }
        auto& program = d_->ground;
        program.bind();
        program.setUniformValue("camera", matrix);
        program.setUniformValue("area", QVector4D(float(scene.view.left() - centre.x()), float(scene.view.top() - centre.y()),
                                                  float(scene.view.width()), float(scene.view.height())));
        program.setUniformValue("map", 0);
        d_->texture->bind(0);
        d_->quad.bind();
        const int corner = program.attributeLocation("corner");
        gl->glEnableVertexAttribArray(GLuint(corner));
        gl->glVertexAttribPointer(GLuint(corner), 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        gl->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        gl->glDisableVertexAttribArray(GLuint(corner));
        d_->quad.release();
        d_->texture->release(0);
        program.release();
    }

    gl->glEnable(GL_DEPTH_TEST);
    gl->glDepthFunc(GL_LESS);
    const QVector2D unit(float(kMeshUnit), float(.1 / scene.metresPerUnit));
    auto& program = d_->mesh;
    program.bind();
    program.setUniformValue("camera", matrix);
    program.setUniformValue("unit", unit);
    program.setUniformValue("wallDark", rgb(scene.wallDark));
    program.setUniformValue("wallLight", rgb(scene.wallLight));
    program.setUniformValue("roof", rgb(scene.roof));
    // xy: direction of view in ground metres; z: the vehicle along it.
    const double b = camera.bearing * std::acos(-1.) / 180, metres = scene.metresPerUnit;
    const QPointF ahead(std::sin(b) * metres, std::cos(b) * metres);
    const QPointF vehicle = scene.clearAround.value_or(centre) - centre;
    program.setUniformValue("clearing", QVector3D(float(ahead.x()), float(ahead.y()), float(QPointF::dotProduct(vehicle, ahead))));
    program.setUniformValue("fade", scene.clearAround ? kFade : 0.f);
    const auto vertex = GLuint(program.attributeLocation("vertex")), height = GLuint(program.attributeLocation("height")),
               shade = GLuint(program.attributeLocation("shade"));
    for (const auto a : {vertex, height, shade}) gl->glEnableVertexAttribArray(a);
    // See-through buildings: first only their depth, then only the nearest surface is blended.
    const int passes = scene.clearAround ? 2 : 1;
    for (int pass = 0; pass < passes; ++pass) {
    if (passes == 2) {
        const auto on = GLboolean(pass == 1 ? GL_TRUE : GL_FALSE);
        gl->glColorMask(on, on, on, GL_FALSE); // the layer itself stays opaque
        if (pass == 1) {
            gl->glDepthFunc(GL_LEQUAL);
            gl->glEnable(GL_BLEND);
            gl->glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }
    }
    for (const auto& tile : scene.tiles) {
        if (!tile.mesh) continue;
        auto& b = d_->upload(tile, stats_);
        if (pass == 0) { ++stats_.tiles; stats_.buildings += b.buildings; stats_.triangles += b.triangles; }
        if (b.indexCount == 0) continue;
        program.setUniformValue("origin", QVector2D(float(tile.origin.x() - centre.x()), float(tile.origin.y() - centre.y())));
        b.vertices.bind(); b.indices.bind();
        gl->glVertexAttribPointer(vertex, 2, GL_SHORT, GL_FALSE, sizeof(MeshVertex), offset(offsetof(MeshVertex, x)));
        gl->glVertexAttribPointer(height, 1, GL_UNSIGNED_SHORT, GL_FALSE, sizeof(MeshVertex), offset(offsetof(MeshVertex, z)));
        gl->glVertexAttribPointer(shade, 1, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(MeshVertex), offset(offsetof(MeshVertex, shade)));
        gl->glDrawElements(GL_TRIANGLES, b.indexCount, GL_UNSIGNED_INT, nullptr);
        b.indices.release(); b.vertices.release();
    }
    }
    gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    gl->glDisable(GL_BLEND);
    gl->glDepthFunc(GL_LESS);
    for (const auto a : {vertex, height, shade}) gl->glDisableVertexAttribArray(a);
    program.release();
    gl->glDisable(GL_DEPTH_TEST);

    // Free what has not been drawn for longest once the budget is exceeded.
    for (const auto& b : std::as_const(d_->tiles)) stats_.gpuBytes += b->bytes;
    while (stats_.gpuBytes > kGpuBudget) {
        auto oldest = d_->tiles.end();
        for (auto it = d_->tiles.begin(); it != d_->tiles.end(); ++it)
            if ((*it)->used != d_->frame && (oldest == d_->tiles.end() || (*it)->used < (*oldest)->used)) oldest = it;
        if (oldest == d_->tiles.end()) break;
        stats_.gpuBytes -= (*oldest)->bytes;
        d_->tiles.erase(oldest);
    }
    return true;
}
}
