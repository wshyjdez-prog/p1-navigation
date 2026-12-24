#pragma once
#include "pal/linux/renderer/BuildingLayer.h"
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPainter>
#include <functional>
#include <utility>
namespace p1::ui {
// OpenGL surface that covers the map canvas while GPU rendering is on. Input
// goes through to the canvas below it.
//
// Create it before the window is shown and then only show/hide it: Qt 6.4.2
// recreates the native window when an OpenGL widget joins a visible one, which
// crashes on Wayland (QWaylandAbstractDecoration::update, 8 of 10 runs).
class MapGlLayer final : public QOpenGLWidget {
public:
    // ground: the tilted map in plain OpenGL, before paint adds the rest.
    using Ground=std::function<void(renderer::BuildingLayer&,QSize)>;
    MapGlLayer(QWidget* canvas,Ground ground,std::function<void(QPainter&)> paint)
        :QOpenGLWidget(canvas),ground_(std::move(ground)),paint_(std::move(paint)) {
        QSurfaceFormat format=QSurfaceFormat::defaultFormat();format.setSamples(4);format.setDepthBufferSize(24);setFormat(format);
        setObjectName("mapGlLayer");setAttribute(Qt::WA_TransparentForMouseEvents);setFocusPolicy(Qt::NoFocus);
        hide();
    }
    // The base class destroys the context later and must not call back into this one.
    ~MapGlLayer() override {if(context())disconnect(context(),nullptr,this,nullptr);releaseBuffers();}
protected:
    // A new context (first use, or the widget moved to another window) starts empty.
    void initializeGL() override {connect(context(),&QOpenGLContext::aboutToBeDestroyed,this,&MapGlLayer::releaseBuffers,Qt::UniqueConnection);}
    void paintGL() override {
        ground_(buildings_,size()*devicePixelRatioF());
        QPainter painter(this);painter.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing|QPainter::SmoothPixmapTransform);paint_(painter);
    }
private:
    void releaseBuffers() {if(!context())return;makeCurrent();buildings_.release();doneCurrent();}
    renderer::BuildingLayer buildings_;
    Ground ground_;
    std::function<void(QPainter&)> paint_;
};
}
