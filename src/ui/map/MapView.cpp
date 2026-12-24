#include "MapPage.h"
#include "TilePyramid.h"
#include "SimulatedDrive.h"
#ifdef P1_GEOCLUE2_AVAILABLE
#include "pal/linux/location/GeoClue2LocationSource.h"
#endif
#include <QStandardItemModel>
#include "app/location/CurrentLocation.h"
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "contracts/ImportedDataset.h"
#include "data/import/PoiSearch.h"
#include <QLabel>
#include <QFontMetricsF>
#include <QLineEdit>
#include <QToolButton>
#include "data/osmx/OsmxCache.h"
#include "pal/linux/renderer/LinuxRenderer.h"
#include "pal/linux/renderer/GpuSupport.h"
#include "pal/linux/renderer/MapCamera.h"
#include "MapFrame.h"
#include "MapGlLayer.h"
#include "BuildingStore.h"
#include "FollowCamera.h"
#include "SceneLabels.h"
#include "RouteSplit.h"
#include "ui/common/Components.h"
#include "ui/common/Theme.h"
#include <QtConcurrent>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileDialog>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QGridLayout>
#include <QMenu>
#include <QActionGroup>
#include <QComboBox>
#include <tuple>
#include <functional>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QShortcut>
#include <QTimer>
#include <QWheelEvent>
#include <cmath>

namespace p1::ui {
namespace {
QRectF aspectView(QRectF v,QSize size) {
    const double aspect=double(std::max(1,size.width()))/std::max(1,size.height());
    if(v.width()/v.height()<aspect) {double d=(v.height()*aspect-v.width())/2;v.adjust(-d,0,d,0);}
    else {double d=(v.width()/aspect-v.height())/2;v.adjust(0,-d,0,d);}
    return v;
}
using renderer::MapCamera;
class MapCanvas final : public QWidget {
    Q_OBJECT
public:
    MapCanvas() {
        setObjectName("mapRenderCanvas");setMinimumSize(300,260);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
        setFocusPolicy(Qt::StrongFocus);setCursor(Qt::OpenHandCursor);
        setAttribute(Qt::WA_OpaquePaintEvent);setMouseTracking(true);
        setAccessibleName("地图：拖动浏览，滚轮缩放，右键或菜单键设置起终点；导航时可拖动当前位置图标");
    }
    // Screen positions that start a vehicle drag (the matched vehicle icon and
    // the simulated true position); empty when no navigation is shown.
    // Pressing within kHandleRadius drags instead of panning the map.
    static constexpr double kHandleRadius=20;
    void setDragHandles(const QVector<QPointF>& handles) {
        handles_=handles;setProperty("dragHandleVisible",!handles.isEmpty());
        if(!handles.isEmpty()){setProperty("dragHandleX",handles.front().x());setProperty("dragHandleY",handles.front().y());}
        if(handles.isEmpty()&&markerDrag_){markerDrag_=false;emit markerDragFinished();}
        if(!drag_&&!markerDrag_) setCursor(Qt::OpenHandCursor);
    }
    bool draggingMarker() const {return markerDrag_;}
    void setFrame(const QImage& frame,QRectF view) {frame_=frame;frameView_=view;setProperty("hasFrame",true);refresh();}
    void setViewport(const MapCamera& camera,QColor background) {camera_=camera;view_=camera.view;background_=background;refresh();}
    void setNotice(const QString& text) {notice_=text;setProperty("mapNotice",text);refresh();}
    // GPU rendering: the scene is painted straight into the OpenGL layer for
    // the current view, instead of a frame prepared by the CPU worker.
    using ScenePainter=std::function<void(QPainter&,const MapCamera&)>;
    // Tilted view: ground and buildings, drawn with OpenGL below the scene.
    void setGround(std::shared_ptr<const renderer::GroundScene> ground) {ground_=std::move(ground);refresh();}
    void createGpuLayer() {if(!gl_)gl_=new MapGlLayer(this,[this](renderer::BuildingLayer& layer,QSize framebuffer){
        if(camera_.flat()||!ground_||!view_.isValid())return;
        QElapsedTimer timer;timer.start();
        if(!layer.draw(camera_,*ground_,framebuffer)){QMetaObject::invokeMethod(this,[this,error=layer.error()]{emit groundFailed(error);},Qt::QueuedConnection);return;}
        const auto& stats=layer.stats();setProperty("groundPaintMs",timer.nsecsElapsed()/1e6);
        setProperty("buildingTiles",stats.tiles);setProperty("buildingCount",stats.buildings);setProperty("buildingTriangles",stats.triangles);
        setProperty("buildingGpuBytes",stats.gpuBytes);
    },[this](QPainter& p){
        QElapsedTimer timer;timer.start();
        if(scene_&&view_.isValid())scene_(p,camera_);else p.fillRect(rect(),background_);
        paintNotice(p);setProperty("gpuPaintMs",timer.nsecsElapsed()/1e6);setProperty("gpuFrames",property("gpuFrames").toULongLong()+1);});}
    bool gpuActive() const {return gl_&&gl_->isVisibleTo(this);}
    void setGpuActive(bool on) {
        if(!gl_||on==gpuActive()) return;
        if(on){gl_->setGeometry(rect());gl_->lower();gl_->show();} // below the navigation bar and POI card
        // Keep the last picture until the CPU worker delivers its first frame.
        else{if(gl_->isValid()&&scene_){frame_=gl_->grabFramebuffer();frame_.setDevicePixelRatio(1);frameView_=view_;}gl_->hide();scene_=nullptr;}
        refresh();
    }
    void setScene(ScenePainter scene) {scene_=std::move(scene);setProperty("hasFrame",true);refresh();}
signals:
    void resized();
    void zoomed(double factor);
    // fraction: shift of the flat map; at: where the pointer is now, null for the centre.
    void panned(QPointF fraction,QPointF at=QPointF());
    void orbited(QPointF pixels); // turn and tilt
    void groundFailed(const QString& error);
    void clicked(QPointF fraction);
    void menuRequested(QPoint position);
    void markerDragStarted();
    void markerDragged(QPointF fraction);
    void markerDragFinished();
protected:
    void paintEvent(QPaintEvent*) override {
        if(gpuActive()) return; // covered by the OpenGL layer
        QPainter p(this);p.fillRect(rect(),background_);
        if(!frame_.isNull()) p.drawImage(mapFrameTargetRect(frameView_,view_,size()),frame_);
        else {p.setPen(palette().text().color());p.drawText(rect(),Qt::AlignCenter,"从菜单选择已导入地图，或先导入地图文件");}
        paintNotice(p);
    }
    void paintNotice(QPainter& p) {
        if(!notice_.isEmpty()) {
            const QRect bounds(20,height()-118,std::max(1,width()-40),48);
            const auto textRect=p.fontMetrics().boundingRect(bounds,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextWordWrap,notice_);
            p.fillRect(textRect.adjusted(-8,-4,8,4),palette().base());
            p.setPen(palette().text().color());p.drawText(bounds,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextWordWrap,notice_);
        }
    }
    void resizeEvent(QResizeEvent*) override {if(gl_)gl_->setGeometry(rect());emit resized();}
    void wheelEvent(QWheelEvent* e) override {
        const int delta=e->angleDelta().y()?e->angleDelta().y():e->pixelDelta().y();
        if(delta) emit zoomed(delta>0?.8:1.25);
        e->accept();
    }
    void mousePressEvent(QMouseEvent* e) override {
        if(e->button()==Qt::MiddleButton||(e->button()==Qt::LeftButton&&e->modifiers().testFlag(Qt::ControlModifier))) {
            orbit_=true;last_=e->position();setCursor(Qt::SizeAllCursor);return;}
        if(e->button()!=Qt::LeftButton) return;
        if(overHandle(e->position())) {
            markerDrag_=true;setCursor(Qt::ClosedHandCursor);emit markerDragStarted();return;
        }
        pressed_=last_=e->position();drag_=true;moved_=false;setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent* e) override {
        if(orbit_) {const auto delta=e->position()-last_;last_=e->position();emit orbited(delta);return;}
        if(markerDrag_) {emit markerDragged({e->position().x()/width(),e->position().y()/height()});return;}
        if(!drag_) {setCursor(overHandle(e->position())?Qt::SizeAllCursor:Qt::OpenHandCursor);return;}
        if(!moved_&&(e->position()-pressed_).manhattanLength()<=4) return;
        const auto delta=e->position()-last_;last_=e->position();moved_=true;
        emit panned({-delta.x()/width(),delta.y()/height()},last_);
    }
    void mouseReleaseEvent(QMouseEvent* e) override {
        if(orbit_&&(e->button()==Qt::MiddleButton||e->button()==Qt::LeftButton)) {orbit_=false;setCursor(Qt::OpenHandCursor);return;}
        if(e->button()!=Qt::LeftButton) return;
        if(markerDrag_) {markerDrag_=false;setCursor(overHandle(e->position())?Qt::SizeAllCursor:Qt::OpenHandCursor);emit markerDragFinished();return;}
        if(drag_&&!moved_) emit clicked({e->position().x()/width(),e->position().y()/height()});
        drag_=false;setCursor(Qt::OpenHandCursor);
    }
    void contextMenuEvent(QContextMenuEvent* e) override {
        emit menuRequested(e->reason()==QContextMenuEvent::Keyboard?rect().center():e->pos());e->accept();
    }
    void keyPressEvent(QKeyEvent* e) override {
        const bool turn=e->modifiers().testFlag(Qt::ShiftModifier);
        auto arrow=[&](double x,double y){if(turn)emit orbited({x*40,-y*40});else emit panned({x*.2,y*.2});};
        switch(e->key()) {
        case Qt::Key_Left:arrow(-1,0);break;
        case Qt::Key_Right:arrow(1,0);break;
        case Qt::Key_Up:arrow(0,1);break;
        case Qt::Key_Down:arrow(0,-1);break;
        case Qt::Key_Plus:case Qt::Key_Equal:emit zoomed(.8);break;
        case Qt::Key_Minus:emit zoomed(1.25);break;
        default:QWidget::keyPressEvent(e);return;
        }
        e->accept();
    }
private:
    void refresh() {if(gpuActive())gl_->update();else update();}
    bool overHandle(QPointF position) const {
        for(const auto& handle:handles_)if(QLineF(handle,position).length()<=kHandleRadius)return true;
        return false;}
    QImage frame_;QRectF frameView_,view_;QColor background_{"#F2F3F4"};
    QString notice_;QPointF pressed_,last_;bool drag_=false,moved_=false,markerDrag_=false,orbit_=false;
    QVector<QPointF> handles_;
    MapGlLayer* gl_=nullptr;ScenePainter scene_;
    MapCamera camera_;std::shared_ptr<const renderer::GroundScene> ground_;
};
struct Prepared {renderer::RenderResult render;double totalMs=0;QImage tile;QString tileKey;};
// One simulated GPS fix for drawing; age 0 = newest, 1 = oldest kept.
struct GpsDot {QPointF geo;double accuracyM=0;double age=0;bool latest=false;};
// The user's own location from the 定位 button (GeoClue2 or IP lookup).
struct UserFix {QPointF geo;double accuracyM=0;bool ip=false;};
// Same shape as LinuxRenderer's CurrentPosition marker (halo, white ring, heading arrow),
// in map.position blue for the user's own location.
void drawPositionIcon(QPainter& p,QPointF c,QColor color,bool dark,double headingDeg=0,double radius=11){
    p.save();QColor halo=color;halo.setAlpha(42);p.setPen(Qt::NoPen);p.setBrush(halo);p.drawEllipse(c,radius+7,radius+7);
    p.setPen(QPen(Qt::white,3));p.setBrush(color);p.drawEllipse(c,radius,radius);
    p.translate(c);p.rotate(headingDeg);QPainterPath arrow;arrow.moveTo(0,-radius+2);arrow.lineTo(radius-4,radius-4);
    arrow.lineTo(0,radius-6);arrow.lineTo(-radius+4,radius-4);arrow.closeSubpath();
    p.setPen(Qt::NoPen);p.setBrush(dark?QColor("#1B2A55"):QColor(Qt::white));p.drawPath(arrow);p.restore();
}
// Simulated GPS fixes: soft, semi-transparent blobs that fade with age, plus
// the reported-accuracy circle of the newest fix. They are drawn after the
// renderer frame, so the current-position marker and the guidance card are
// clipped out to keep both readable.
void drawGpsCloud(QPainter& p,const QVector<GpsDot>& dots,const std::function<QPointF(QPointF)>& screen,
    double metresPerPixel,QColor color,std::optional<QPointF> marker,std::optional<QRectF> card,QSize size) {
    if(dots.isEmpty()) return;
    QPainterPath visible;visible.addRect(QRectF(QPointF(),size));
    if(marker){QPainterPath hole;hole.addEllipse(*marker,18,18);visible=visible.subtracted(hole);}
    if(card){QPainterPath hole;hole.addRoundedRect(*card,14,14);visible=visible.subtracted(hole);}
    p.save();p.setClipPath(visible);p.setPen(Qt::NoPen);
    for(const auto& dot:dots){
        const auto c=screen(dot.geo);const double radius=dot.latest?13:11;
        const int alpha=int(std::lround(185*(1-.7*std::clamp(dot.age,0.,1.))));
        QColor core=color,mid=color,edge=color;core.setAlpha(alpha);mid.setAlpha(alpha*45/100);edge.setAlpha(0);
        QRadialGradient blur(c,radius);blur.setColorAt(0,core);blur.setColorAt(.45,mid);blur.setColorAt(1,edge);
        p.setBrush(blur);p.drawEllipse(c,radius,radius);
        if(dot.latest&&metresPerPixel>0){
            const double r=dot.accuracyM/metresPerPixel;
            if(r>=8){QColor fill=color,ring=color;fill.setAlpha(26);ring.setAlpha(110);
                p.setBrush(fill);p.setPen(QPen(ring,1,Qt::DashLine));p.drawEllipse(c,r,r);p.setPen(Qt::NoPen);}
            QColor dotCore=color;dotCore.setAlpha(210);p.setBrush(dotCore);p.drawEllipse(c,2.5,2.5);
        }
    }
    p.restore();
}
// Map pin: round head with a hole, tapering to a tip at the POI position.
constexpr double kPoiPinHeadY=20;
QPainterPath poiPinPath(QPointF tip,double scale) {
    const double r=9*scale,cy=tip.y()-kPoiPinHeadY*scale,x=tip.x();
    QPainterPath pin;pin.setFillRule(Qt::OddEvenFill);
    pin.moveTo(tip);
    pin.cubicTo(QPointF(x-2.5*scale,tip.y()-6*scale),QPointF(x-r,cy+6*scale),QPointF(x-r,cy));
    pin.arcTo(QRectF(x-r,cy-r,2*r,2*r),180,-180);
    pin.cubicTo(QPointF(x+r,cy+6*scale),QPointF(x+2.5*scale,tip.y()-6*scale),tip);
    pin.closeSubpath();
    pin.addEllipse(QPointF(x,cy),r*.42,r*.42);
    return pin;
}
// First five characters of a POI name; longer names end with an ellipsis.
QString poiShortName(const QString& name) {
    const auto chars=name.trimmed().toUcs4();
    if(chars.size()<=5) return name.trimmed();
    return QString::fromUcs4(reinterpret_cast<const char32_t*>(chars.constData()),5)+QStringLiteral("…");
}
// Everything a map picture shows apart from the base tiles.
struct MapContent {
    app::WorkflowResult state;std::shared_ptr<const app::MapDataSource> map;MapColors colors;bool dark=false;
    std::optional<QPointF> start,end;QVector<QPair<QPointF,QString>> pois;int selectedPoi=-1;QVector<QPointF> track;
    std::optional<contracts::NavigationSnapshot> navigation;QVector<GpsDot> gps;std::optional<QPointF> truth;bool realGps=false;
    std::optional<UserFix> mine;bool startIsMine=false;std::optional<RouteSplit> driven;
    std::optional<VehiclePose> vehicle; // 3D navigation: the smoothly moving icon
};
// Same geometry as LinuxRenderer's guidance overlay.
std::optional<QRectF> guidanceCard(const MapContent& c,QSize size) {
    if(!c.navigation||!c.navigation->guidance)return std::nullopt;
    return QRectF(24,84,std::min(360.,size.width()-48.),116);
}
const char* const kEmptyMapText="从菜单选择已导入地图\n拖动浏览 · 滚轮缩放 · 右键设置起终点";
renderer::MapScene buildScene(const MapContent& c,const MapCamera& camera,std::optional<QPointF>& markerScreen);
void paintForeground(QPainter& p,const MapContent& c,const MapCamera& camera,std::optional<QPointF> markerScreen);
Prepared draw(const MapContent& c,quint64 roadsRevision,QRectF view,QSize size,QImage cache,QString key,
    QImage previousTile,QString previousTileKey,QImage pyramidBase,QRectF pyramidView) {
    QElapsedTimer timer;timer.start();Prepared out;std::optional<QPointF> markerScreen;const MapCamera camera{view,size};auto scene=buildScene(c,camera,markerScreen);
    const auto tileKey=scene.dataVersion+QString("/%1/%2/%3/%4/%5/%6/%7x%8")
        .arg(roadsRevision).arg(view.left(),0,'g',17).arg(view.top(),0,'g',17)
        .arg(view.width(),0,'g',17).arg(view.height(),0,'g',17).arg(c.colors.land.name()).arg(size.width()).arg(size.height());
    QImage base;
    if(previousTileKey==tileKey&&previousTile.size()==size) base=previousTile;
    else {
        base=reprojectMapFrame(pyramidBase,pyramidView,view,size,c.colors.land);
        if(!c.map){QPainter p(&base);p.setPen(c.colors.label);p.drawText(base.rect(),Qt::AlignCenter,kEmptyMapText);}
    }
    out.tile=base;out.tileKey=tileKey;
    scene.tiles.append({tileKey,QRectF(QPointF(),size),base,0,tileKey,renderer::MapSource::Real});
    out.render=renderer::LinuxRenderer::render(
        scene,c.navigation?&*c.navigation:nullptr,size,renderer::RenderMode::CachedBase,0,cache,key);
    if(!out.render.frame.isNull()&&c.map){QPainter p(&out.render.frame);paintForeground(p,c,camera,markerScreen);}
    out.totalMs=timer.nsecsElapsed()/1e6;return out;
}
renderer::MapScene buildScene(const MapContent& c,const MapCamera& camera,std::optional<QPointF>& markerScreen) {
    const auto& state=c.state;const auto& map=c.map;const auto& colors=c.colors;const auto& navigation=c.navigation;
    const auto& start=c.start;const auto& end=c.end;const auto& track=c.track;const auto& gps=c.gps;const bool startIsMine=c.startIsMine;
    renderer::MapScene scene;scene.logicalSize=camera.size;scene.source=renderer::MapSource::Real;
    scene.dataVersion=map?map->info().version:"empty";scene.darkMode=c.dark;
    auto screen=[&](QPointF geo){return camera.screen(mapProject(geo));};
    auto line=[&](const QVector<QPointF>& points,const QString& id,QColor color,double width,int z) {
        if(!map||points.size()<2) return;
        renderer::RouteLine route;route.id=id;route.source=renderer::MapSource::Real;route.dataVersion=scene.dataVersion;
        route.color=color;route.width=width;route.zOrder=z;
        // Points closer than half a pixel add work but nothing visible.
        auto add=[&](auto&& at,int count){
            route.points.clear();route.points.reserve(count);
            for(int i=0;i<count;++i){const QPointF p=at(i);
                if(route.points.isEmpty()||i==count-1||QLineF(route.points.back(),p).length()>=.5)route.points.append(p);}
            if(route.points.size()>=2)scene.routes.append(route);};
        if(camera.flat()){add([&](int i){return screen(points[i]);},int(points.size()));return;}
        // Tilted: the parts of the line in front of the eye.
        QVector<QPointF> world;world.reserve(points.size());for(const auto& geo:points)world.append(mapProject(geo));
        const auto parts=camera.screenLine(world);
        for(int k=0;k<parts.size();++k){route.id=k?id+QString("-%1").arg(k):id;add([&](int i){return parts[k][i];},int(parts[k].size()));}
    };
    // Track points set on the map are drawn below as a 3 px line with numbered
    // dots; a CSV trajectory (different points) keeps the thin observation line.
    // While simulated GPS dots are shown they already represent the observations.
    if(state.observations!=track&&gps.isEmpty()) line(state.observations,"trajectory",colors.track,2,10);
    line(track,"trackPoints",colors.track,3,11);
    // While navigating only the part still ahead is drawn.
    line(c.driven?routeAhead(state.route,*c.driven):state.route,"astar",colors.route,6,12);
    line(state.matched,"fmm",colors.matched,5,14);
    // A start set by 定位到我的位置 is drawn as the blue position icon (overlay) instead of “A”.
    if(map&&start&&!startIsMine) scene.markers.append({"start",screen(*start),renderer::MarkerKind::Start,QColor("#23875B"),"A",10,20});
    if(map&&end) scene.markers.append({"end",screen(*end),renderer::MarkerKind::End,QColor("#D64F50"),"B",10,20});
    if(map&&navigation&&navigation->currentPosition&&
       navigation->currentPosition->coordinate.crs==contracts::CoordinateSystem::WGS84) {
        const auto& position=navigation->currentPosition->coordinate;
        markerScreen=c.vehicle?camera.screen(c.vehicle->world):screen({position.longitudeDeg,position.latitudeDeg});
        const double bearing=c.vehicle?c.vehicle->bearing:navigation->currentPosition->bearingDeg.value_or(0.0);
        scene.markers.append({"current-position",*markerScreen,
            renderer::MarkerKind::CurrentPosition,QColor("#6F42D8"),QString(),c.vehicle?17.:11.,30,bearing-camera.bearing,camera.pitch});
    }
    return scene;
}
void paintForeground(QPainter& p,const MapContent& c,const MapCamera& camera,std::optional<QPointF> markerScreen) {
    const auto& state=c.state;const auto& colors=c.colors;const auto& start=c.start;const auto& end=c.end;
    const auto& pois=c.pois;const int selectedPoi=c.selectedPoi;const auto& track=c.track;const auto& gps=c.gps;const auto& truth=c.truth;
    const bool realGps=c.realGps,startIsMine=c.startIsMine,dark=c.dark;const auto& mine=c.mine;
    const auto view=camera.view;const auto size=camera.size;
    auto screen=[&](QPointF geo){return camera.screen(mapProject(geo));};
    p.setRenderHint(QPainter::Antialiasing);
    // Dashed connectors: chosen start/end -> the road node the route was snapped to.
    if(state.route.size()>=2) {
        p.setPen(QPen(colors.route,2,Qt::DashLine,Qt::RoundCap));
        auto connector=[&](std::optional<QPointF> picked,QPointF snapped){
            if(!picked) return;
            const QPointF a=screen(*picked),b=screen(snapped);const QLineF line(a,b);
            if(line.length()<=12) return; // inside the endpoint marker
            p.drawLine(line.pointAt(10/line.length()),b);
        };
        connector(start,state.route.front());connector(end,state.route.back());
    }
    const auto center=mapUnproject(view.center());const double metresPerPixel=view.width()/size.width()*std::cos(center.y()*std::acos(-1.)/180.);
    const auto card=guidanceCard(c,size);
    drawGpsCloud(p,gps,screen,metresPerPixel,colors.gps,markerScreen,card,size);
    // My location (map.position blue position icon): system fix with its accuracy circle;
    // an IP fix is the route start, drawn without a range.
    if(mine){const auto c=screen(mine->geo);
        const double r=metresPerPixel>0?mine->accuracyM/metresPerPixel:0;
        if(r>=18){QColor fill=colors.position;fill.setAlpha(40);QColor edge=colors.position;edge.setAlpha(140);
            p.setPen(QPen(edge,1.5));p.setBrush(fill);p.drawEllipse(c,r,r);}
        drawPositionIcon(p,c,colors.position,dark);}
    if(startIsMine&&start) drawPositionIcon(p,screen(*start),colors.position,dark);
    // Simulated true position: hollow ring, joined to the matched vehicle by a dotted line.
    // Hidden while it sits on the vehicle icon, so the heading arrow stays visible.
    if(truth&&!(markerScreen&&QLineF(screen(*truth),*markerScreen).length()<14)){const auto t=screen(*truth);
        if(markerScreen&&QLineF(t,*markerScreen).length()>20){QColor link=colors.label;link.setAlpha(150);
            p.setPen(QPen(link,1.5,Qt::DotLine,Qt::RoundCap));const QLineF line(t,*markerScreen);const double end=c.vehicle?22:0; // up to the edge of the 3D icon
            if(line.length()>end+9)p.drawLine(line.pointAt(9/line.length()),line.pointAt(1-end/line.length()));}
        p.setPen(QPen(colors.label,2.5));p.setBrush(QColor(255,255,255,200));p.drawEllipse(t,7,7);
        p.setPen(Qt::NoPen);p.setBrush(colors.label);p.drawEllipse(t,2,2);}
    // POI search results: purple map pins (tip on the POI), then the start of
    // each name beside its pin. Names never cover another name or pin head:
    // the selected one is placed first, then nearest-first; a name tries the
    // right side, then the left, and is left out when both collide.
    QVector<QRectF> heads;
    for(int pass=0;pass<2;++pass)for(int i=0;i<pois.size();++i){
        if((i==selectedPoi)!=(pass==1)) continue; // selected pin on top
        const double scale=i==selectedPoi?1.3:1.;const auto tip=screen(pois[i].first);
        p.setPen(QPen(colors.labelHalo,1.5));p.setBrush(i==selectedPoi?colors.poiSelected:colors.poi);p.drawPath(poiPinPath(tip,scale));
    }
    for(int i=0;i<pois.size();++i){const double scale=i==selectedPoi?1.3:1.;const auto tip=screen(pois[i].first);
        heads.append(QRectF(tip.x()-9*scale,tip.y()-(kPoiPinHeadY+9)*scale,18*scale,(kPoiPinHeadY+9)*scale));}
    QVector<QRectF> names;QVector<int> order;if(selectedPoi>=0&&selectedPoi<pois.size())order.append(selectedPoi);
    for(int i=0;i<pois.size();++i)if(i!=selectedPoi)order.append(i);
    for(int i:order){
        const double scale=i==selectedPoi?1.3:1.;const auto tip=screen(pois[i].first);
        QFont font=p.font();font.setPixelSize(12);font.setBold(i==selectedPoi);const QFontMetricsF fm(font);
        const auto label=poiShortName(pois[i].second);const double w=fm.horizontalAdvance(label),h=fm.height(),baseline=tip.y()-kPoiPinHeadY*scale+fm.ascent()/2-1;
        std::optional<QRectF> spot;
        for(double x:{tip.x()+9*scale+3,tip.x()-9*scale-3-w}){
            const QRectF box(x-2,baseline-fm.ascent()-2,w+4,h+4);bool free=true;
            for(const auto& r:names)if(r.intersects(box)){free=false;break;}
            for(int j=0;free&&j<heads.size();++j)if(j!=i&&heads[j].intersects(box))free=false;
            if(free){spot=box;break;}
        }
        if(!spot) continue;
        names.append(*spot);QPainterPath text;text.addText(QPointF(spot->left()+2,baseline),font,label);
        p.setBrush(Qt::NoBrush);p.setPen(QPen(colors.labelHalo,3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(text);
        p.setPen(Qt::NoPen);p.setBrush(i==selectedPoi?colors.poiSelected:colors.poi);p.drawPath(text);
    }
    // Track points: numbered dots on top of the matched path.
    for(int i=0;i<track.size();++i){
        const auto c=screen(track[i]);const QString number=QString::number(i+1);const double r=number.size()>2?11:9;
        p.setPen(QPen(colors.labelHalo,1.5));p.setBrush(colors.track);p.drawEllipse(c,r,r);
        QFont font=p.font();font.setPixelSize(number.size()>2?9:11);font.setBold(true);p.setFont(font);p.setPen(colors.land);
        p.drawText(QRectF(c.x()-r,c.y()-r,2*r,2*r),Qt::AlignCenter,number);
    }
    p.setFont(QFont());
    // Legend (bottom-right) while track points or a matched path are shown.
    if(track.size()>0||state.matched.size()>1||!gps.isEmpty()||truth||mine||(startIsMine&&start)){
        QFont font=p.font();font.setPixelSize(12);p.setFont(font);const QFontMetricsF fm(font);
        // Marker kinds: 0 line, 1 dot, 2 ring.
        QVector<std::tuple<QColor,QString,int>> rows;
        if(!track.isEmpty()) rows.append({colors.track,QString("轨迹点（%1 个）").arg(track.size()),1});
        if(state.matched.size()>1) rows.append({colors.matched,QStringLiteral("地图匹配路径（FMM/HMM）"),0});
        if(!gps.isEmpty()) rows.append({colors.gps,realGps?QString("真实定位点（GeoClue2，最近 %1 个）").arg(gps.size())
                                                         :QString("GPS 模拟点（含漂移，最近 %1 个）").arg(gps.size()),1});
        if(truth) rows.append({colors.label,QStringLiteral("模拟真实位置（可拖动）"),2});
        if(mine) rows.append({colors.position,QStringLiteral("我的位置（系统定位）"),1});
        if(startIsMine&&start) rows.append({colors.position,QStringLiteral("我的位置（IP 定位，起点）"),1});
        double y=size.height()-16-(rows.size()-1)*20.;
        for(const auto& [color,text,kind]:rows){
            const double x=size.width()-74-fm.horizontalAdvance(text);const QPointF mark(x-14,y-fm.ascent()/2+1);
            if(kind==1){p.setPen(QPen(colors.labelHalo,1.5));p.setBrush(color);p.drawEllipse(mark,5,5);}
            else if(kind==2){p.setPen(QPen(color,2));p.setBrush(colors.labelHalo);p.drawEllipse(mark,5,5);}
            else{p.setPen(QPen(color,4,Qt::SolidLine,Qt::RoundCap));p.drawLine(QPointF(x-24,mark.y()),QPointF(x-6,mark.y()));}
            QPainterPath path;path.addText(QPointF(x,y),font,text);
            p.setBrush(Qt::NoBrush);p.setPen(QPen(colors.labelHalo,3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(path);
            p.setPen(Qt::NoPen);p.setBrush(colors.label);p.drawPath(path);y+=20;
        }
        p.setFont(QFont());
    }
    p.setBrush(Qt::NoBrush);p.setPen(QPen(colors.label,2));
    const double target=metresPerPixel*100;const double unit=std::pow(10.,std::floor(std::log10(std::max(.001,target))));double distance=unit;
    for(double step:{1.,2.,5.})if(step*unit<=target)distance=step*unit;
    const double width=distance/metresPerPixel;
    p.drawLine(QPointF(20,size.height()-38),QPointF(20+width,size.height()-38));
    p.drawText(QPointF(20,size.height()-48),distance>=1000?QString("%1 km").arg(distance/1000):QString("%1 m").arg(distance));
    p.drawText(QPointF(20,size.height()-16),camera.pitch<1?c.map->info().attribution:QStringLiteral("© OpenStreetMap contributors · 部分建筑高度据 3D-GloBFP 估算"));
}
// GPU rendering: base map, routes, markers and foreground for the current view.
// A tilted view already has its ground and buildings below.
void paintMap(QPainter& p,const MapContent& c,const QImage& base,QRectF baseView,const MapCamera& camera,SceneLabels& labels,double now) {
    const auto view=camera.view;const auto size=camera.size;
    if(camera.flat())p.fillRect(QRectF(QPointF(),size),c.colors.land);
    if(!c.map){p.setPen(c.colors.label);p.drawText(QRectF(QPointF(),size),Qt::AlignCenter,kEmptyMapText);return;}
    if(camera.flat()&&!base.isNull()&&baseView.isValid())p.drawImage(mapFrameTargetRect(baseView,view,size),base);
    std::optional<QPointF> markerScreen;const auto scene=buildScene(c,camera,markerScreen);
    renderer::LinuxRenderer::paintOverlays(p,scene,c.navigation?&*c.navigation:nullptr);
    if(!camera.flat()) {
        QVector<QRectF> blocked;if(const auto card=guidanceCard(c,size))blocked.append(*card);
        for(const auto& marker:scene.markers){const double r=marker.radius+4;blocked.append(QRectF(marker.position-QPointF(r,r),QSizeF(2*r,2*r)));}
        // Scale bar with attribution, and the legend.
        blocked.append(QRectF(0,size.height()-68,470,68));blocked.append(QRectF(size.width()-370,size.height()-60,370,60));
        labels.setColors(c.colors);labels.setBuildingNames(!c.vehicle);labels.paint(p,camera,blocked,now);
    }
    paintForeground(p,c,camera,markerScreen);
}
class MapPage final : public QWidget {
    Q_OBJECT
public:
    MapPage(Theme& theme,app::NavigationWorkflow* flow,QString directory,QWidget* parent)
        :QWidget(parent),theme_(theme),flow_(flow),directory_(std::move(directory)),pyramid_(this,directory_.isEmpty()?QString():QDir(directory_).filePath("map-pyramids")) {
        setObjectName("mapPage");auto* layout=new QGridLayout(this);layout->setContentsMargins(0,0,0,0);
        canvas_=new MapCanvas;layout->addWidget(canvas_,0,0);
        auto* tools=new QWidget;tools->setObjectName("mapFloatingTools");
        auto* buttons=new QHBoxLayout(tools);buttons->setContentsMargins(16,16,16,0);buttons->setSpacing(8);
        auto* menuButton=button("菜单");menuButton->setObjectName("mapMenuButton");menuButton->setAccessibleName("地图菜单");buttons->addWidget(menuButton);
        plan_=button("计算路线");plan_->setObjectName("calculateRoute");buttons->addWidget(plan_);plan_->hide();
        // 导航: plans the A-B route when needed, then starts the simulated navigation.
        navigate_=button("导航",true);navigate_->setObjectName("startMapNavigation");navigate_->setAccessibleName("规划路线并开始导航");
        navigate_->setToolTip("规划起点到终点的路线并开始导航（定位来源在底部导航栏选择：模拟或真实 GeoClue2）");buttons->addWidget(navigate_);navigate_->hide();
        layout->addWidget(tools,0,0,Qt::AlignTop|Qt::AlignLeft);
        // POI search: a small button top-right that expands into a top-centre bar.
        auto* searchArea=new QWidget;searchArea->setObjectName("poiSearchArea");auto* searchLayout=new QHBoxLayout(searchArea);searchLayout->setContentsMargins(16,16,16,0);
        searchButton_=button(QString());searchButton_->setObjectName("poiSearchButton");searchButton_->setIconSize(QSize(24,24));searchButton_->setAccessibleName("搜索兴趣点");
        searchButton_->setToolTip("搜索兴趣点（需先右键地图设置起点）");searchLayout->addWidget(searchButton_);
        layout->addWidget(searchArea,0,0,Qt::AlignTop|Qt::AlignRight);
        // 定位到我的位置 (bottom-right): GeoClue2 first, IP lookup when the system has no location.
        auto* locateArea=new QWidget;locateArea->setObjectName("locateArea");auto* locateLayout=new QVBoxLayout(locateArea);locateLayout->setContentsMargins(0,0,16,16);locateLayout->setSpacing(8);
        // 1 号（第 4 次作业）：语音控制按钮，位于“定位”上方。地图页只发意图信号，语音服务由应用层接入；
        // 构建不含语音时应用层不启用，按钮保持隐藏。
        voiceButton_=button(QString());voiceButton_->setObjectName("voiceControlButton");voiceButton_->setIconSize(QSize(24,24));
        voiceButton_->setAccessibleName("语音控制");voiceButton_->setToolTip(voiceIdleTip());voiceButton_->hide();locateLayout->addWidget(voiceButton_);
        // Shown in 3D navigation after the map was moved away from the vehicle.
        recenter_=button(QString());recenter_->setObjectName("recenterVehicle");recenter_->setIconSize(QSize(24,24));recenter_->setAccessibleName("回到车辆");
        recenter_->setToolTip("回到车辆位置并继续跟随");recenter_->hide();locateLayout->addWidget(recenter_);
        // Map layer: flat, or a 3D city that shows its buildings once the map is close enough.
        layerButton_=button(QString());layerButton_->setObjectName("mapLayerButton");layerButton_->setIconSize(QSize(24,24));locateLayout->addWidget(layerButton_);
        locate_=button(QString());locate_->setObjectName("locateMeButton");locate_->setIconSize(QSize(24,24));locate_->setAccessibleName("定位到我的位置");
        locate_->setToolTip("定位到我的位置（系统定位不可用时用 IP 定位，城市级）");locateLayout->addWidget(locate_);
        layout->addWidget(locateArea,0,0,Qt::AlignBottom|Qt::AlignRight);
        locator_=new app::CurrentLocation(this);locator_->setObjectName("currentLocation");
        searchBar_=new QFrame;searchBar_->setObjectName("poiSearchBar");searchBar_->setFrameShape(QFrame::NoFrame);
        auto* bar=new QHBoxLayout(searchBar_);bar->setContentsMargins(0,0,0,0);bar->setSpacing(8);
        searchInput_=new QLineEdit;searchInput_->setObjectName("poiSearchInput");searchInput_->setPlaceholderText("输入兴趣点名称，回车搜索（离起点最近的 20 个）");
        searchInput_->setMinimumWidth(360);searchInput_->setClearButtonEnabled(true);bar->addWidget(searchInput_);
        auto* close=new QToolButton;close->setObjectName("poiSearchClose");close->setText("关闭");close->setAccessibleName("关闭搜索并清除结果");bar->addWidget(close);
        auto* barHolder=new QWidget;auto* holderLayout=new QHBoxLayout(barHolder);holderLayout->setContentsMargins(0,16,0,0);holderLayout->addWidget(searchBar_);
        layout->addWidget(barHolder,0,0,Qt::AlignTop|Qt::AlignHCenter);searchBar_->hide();
        poiInfo_=new QLabel(canvas_);poiInfo_->setObjectName("poiInfo");poiInfo_->setAutoFillBackground(true);poiInfo_->setFrameShape(QFrame::StyledPanel);
        poiInfo_->setMargin(8);poiInfo_->setTextFormat(Qt::RichText);poiInfo_->hide();
        navPanel_=new QFrame(canvas_);navPanel_->setObjectName("navigationPanel");navPanel_->setFrameShape(QFrame::NoFrame);
        navPanel_->setAttribute(Qt::WA_StyledBackground,true);navPanel_->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Fixed);
        auto* navLayout=new QHBoxLayout(navPanel_);navLayout->setContentsMargins(14,10,14,10);navLayout->setSpacing(8);
        navSource_=new QLabel("模拟导航");navSource_->setObjectName("navigationSource");navLayout->addWidget(navSource_);
        // Location source: simulated GPS (truth + drift) or real positioning (4 号 GeoClue2 LocationAdapter).
        navLocation_=new QComboBox;navLocation_->setObjectName("navigationLocationSource");navLocation_->setAccessibleName("定位来源");
        navLocation_->addItem("模拟定位",false);navLocation_->addItem("真实定位（GeoClue2）",true);
        navLocation_->setToolTip("模拟定位：沿路线行驶并加漂移，可拖动；真实定位：系统 GeoClue2 定位服务");
#ifndef P1_GEOCLUE2_AVAILABLE
        if(auto* model=qobject_cast<QStandardItemModel*>(navLocation_->model())) {auto* item=model->item(1);item->setEnabled(false);
            item->setToolTip("本程序构建时缺少 Qt6::DBus，未包含 GeoClue2 定位");}
#endif
        navLayout->addWidget(navLocation_);
        navState_=new QLabel("路线已就绪");navState_->setObjectName("navigationState");navState_->setMinimumWidth(145);navLayout->addWidget(navState_);
        navStart_=button("开始导航",true);navStart_->setObjectName("navigationStart");navLayout->addWidget(navStart_);
        navPause_=button("暂停");navPause_->setObjectName("navigationPause");navPause_->setEnabled(false);navLayout->addWidget(navPause_);
        navStop_=button("停止");navStop_->setObjectName("navigationStop");navStop_->setEnabled(false);navLayout->addWidget(navStop_);
        navSpeed_=new QComboBox;navSpeed_->setObjectName("navigationSpeed");navSpeed_->setAccessibleName("模拟回放速度");
        navSpeed_->addItem("1×",1.0);navSpeed_->addItem("2×",2.0);navSpeed_->addItem("4×",4.0);
        navSpeed_->setFixedWidth(76);navLayout->addWidget(navSpeed_);
        // Voice guidance on/off for this navigation page (announcements go to the voice bridge).
        navVoice_=button("播报：开");navVoice_->setObjectName("navigationVoice");navVoice_->setCheckable(true);navVoice_->setChecked(true);
        navVoice_->setAccessibleName("导航语音播报开关");navVoice_->setToolTip("转弯、限速与到达提示的语音播报");navLayout->addWidget(navVoice_);
        navPanel_->hide();
        // Asked before a voice command replaces the destination or clears the route.
        confirm_=new QFrame(canvas_);confirm_->setObjectName("voiceConfirm");confirm_->setFrameShape(QFrame::NoFrame);confirm_->setAttribute(Qt::WA_StyledBackground,true);
        auto* confirmLayout=new QHBoxLayout(confirm_);confirmLayout->setContentsMargins(18,10,14,10);confirmLayout->setSpacing(8);
        confirmText_=new QLabel;confirmText_->setObjectName("voiceConfirmText");confirmText_->setTextFormat(Qt::PlainText);confirmLayout->addWidget(confirmText_);confirmLayout->addSpacing(8);
        auto* refuse=button("取消");refuse->setObjectName("voiceConfirmNo");confirmLayout->addWidget(refuse);
        auto* agree=button("确认",true);agree->setObjectName("voiceConfirmYes");confirmLayout->addWidget(agree);confirm_->hide();
        connect(refuse,&QPushButton::clicked,this,[this]{emit confirmationAnswered(false);});
        connect(agree,&QPushButton::clicked,this,[this]{emit confirmationAnswered(true);});
        auto stylePopups=[this]{const auto& c=theme_.colors();
            confirm_->setStyleSheet(QString("QFrame#voiceConfirm{background:%1;border:1px solid %2;border-radius:18px;}QLabel#voiceConfirmText{color:%3;font-weight:600;}").arg(c.raised,c.border,c.text));
            poiInfo_->setStyleSheet(QString("QLabel#poiInfo{background:%1;color:%2;border:1px solid %3;border-radius:10px;}").arg(c.raised,c.text,c.border));
            navPanel_->setStyleSheet(QString(
                "QFrame#navigationPanel{background:%1;border:1px solid %2;border-radius:18px;}"
                "QLabel#navigationSource{color:%3;background:%4;border-radius:8px;padding:5px 9px;font-weight:600;}"
                "QLabel#navigationState{color:%5;font-weight:500;}")
                .arg(c.raised,c.border,c.info,c.infoBg,c.text));
            // Only the input and close button are visible; the bar around them stays transparent over the map.
            searchBar_->setStyleSheet(QString("QFrame#poiSearchBar{background:transparent;border:none;}"
                "QToolButton#poiSearchClose{background:%1;color:%2;border:none;border-radius:12px;min-height:42px;padding:0 18px;font-weight:500;}"
                "QToolButton#poiSearchClose:hover{background:%3;}QToolButton#poiSearchClose:pressed{background:%4;}"
                "QToolButton#poiSearchClose:focus{border:2px solid %5;}").arg(c.primary,c.onPrimary,c.primaryHover,c.primaryPressed,c.focus));
            // Blue magnifier (state.info) replaces the "搜索" text on the collapsed search button.
            QIcon magnifier;
            for(int size:{24,48}) {
                QPixmap pixmap(size*2,size*2);pixmap.setDevicePixelRatio(2);pixmap.fill(Qt::transparent);
                QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);p.scale(size/24.,size/24.);
                p.setPen(QPen(QColor(c.info),2.4,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                p.drawEllipse(QPointF(10.5,10.5),6.5,6.5);p.drawLine(QPointF(15.3,15.3),QPointF(20.5,20.5));
                p.end();magnifier.addPixmap(pixmap);
            }
            searchButton_->setIcon(magnifier);
            searchButton_->setStyleSheet("QPushButton#poiSearchButton{padding:0;min-width:42px;max-width:42px;min-height:42px;max-height:42px;}");
            // Crosshair "locate me" icon in map.position.
            QIcon crosshair;const QColor ink=mapColors(theme_.isDark()).position;
            for(int size:{24,48}) {
                QPixmap pixmap(size*2,size*2);pixmap.setDevicePixelRatio(2);pixmap.fill(Qt::transparent);
                QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);p.scale(size/24.,size/24.);
                p.setPen(QPen(ink,2.2,Qt::SolidLine,Qt::RoundCap));p.setBrush(Qt::NoBrush);p.drawEllipse(QPointF(12,12),6.5,6.5);
                for(const auto& [a,b]:{std::pair{QPointF(12,2.5),QPointF(12,5.5)},std::pair{QPointF(12,18.5),QPointF(12,21.5)},
                                       std::pair{QPointF(2.5,12),QPointF(5.5,12)},std::pair{QPointF(18.5,12),QPointF(21.5,12)}}) p.drawLine(a,b);
                p.setPen(Qt::NoPen);p.setBrush(ink);p.drawEllipse(QPointF(12,12),2.6,2.6);
                p.end();crosshair.addPixmap(pixmap);
            }
            locate_->setIcon(crosshair);
            locate_->setStyleSheet("QPushButton#locateMeButton{padding:0;min-width:42px;max-width:42px;min-height:42px;max-height:42px;}");
            // Navigation arrow, like the vehicle icon.
            QIcon arrow;
            for(int size:{24,48}) {
                QPixmap pixmap(size*2,size*2);pixmap.setDevicePixelRatio(2);pixmap.fill(Qt::transparent);
                QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);p.scale(size/24.,size/24.);
                p.setPen(QPen(QColor(c.primary),1.5,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(QColor(c.primary));
                p.drawPolygon(QPolygonF({{12,3},{19,20},{12,16},{5,20}}));p.end();arrow.addPixmap(pixmap);
            }
            recenter_->setIcon(arrow);
            recenter_->setStyleSheet("QPushButton#recenterVehicle{padding:0;min-width:42px;max-width:42px;min-height:42px;max-height:42px;}");
            styleLayerButton();
            styleVoiceButton();};
        stylePopups();connect(&theme_,&Theme::changed,this,stylePopups);
        connect(searchButton_,&QPushButton::clicked,this,&MapPage::openSearch);
        connect(locate_,&QPushButton::clicked,this,&MapPage::locateMe);
        connect(voiceButton_,&QPushButton::clicked,this,&MapPage::voiceControlRequested);
        connect(recenter_,&QPushButton::clicked,this,&MapPage::startFollow);
        connect(locator_,&app::CurrentLocation::progress,this,[this](const QString& text){workflowStatus_=text;noticeTimer_.stop();updateNotice();});
        connect(locator_,&app::CurrentLocation::located,this,&MapPage::showMyLocation);
        connect(locator_,&app::CurrentLocation::failed,this,[this](const QString& reason){
            if(std::exchange(locateAsStart_,false)) emit myLocationFailed(reason);
            locate_->setEnabled(true);canvas_->setProperty("myLocationError",reason);
            workflowStatus_=reason;noticeTimer_.stop();updateNotice();});
        connect(close,&QToolButton::clicked,this,&MapPage::closeSearch);
        connect(searchInput_,&QLineEdit::returnPressed,this,&MapPage::searchPois);
        // Truth -> simulated GPS -> FMM matching -> displayed vehicle (SimulatedDrive).
        drive_=new SimulatedDrive(flow_,this);drive_->setObjectName("simulatedDrive");
        connect(navVoice_,&QPushButton::toggled,this,[this](bool on){drive_->setVoiceEnabled(on);navVoice_->setText(on?QStringLiteral("播报：开"):QStringLiteral("播报：关"));});
        connect(drive_,&SimulatedDrive::announcement,this,[this](const QString& text){canvas_->setProperty("lastAnnouncement",text);});
        connect(drive_,&SimulatedDrive::failed,this,[this](const QString& reason){workflowStatus_=reason;noticeTimer_.stop();updateNotice();});
        connect(drive_,&SimulatedDrive::notice,this,&MapPage::showVoiceStatus);
        connect(drive_,&SimulatedDrive::changed,this,[this]{updateNavigationControls();updateVehicle();schedule();});
        connect(navStart_,&QPushButton::clicked,this,&MapPage::startNavigation);
        connect(navPause_,&QPushButton::clicked,this,[this]{drive_->setPaused(!drive_->paused());});
        connect(navStop_,&QPushButton::clicked,this,&MapPage::stopNavigation);
        connect(navigate_,&QPushButton::clicked,this,&MapPage::navigate);
        connect(canvas_,&MapCanvas::markerDragStarted,this,[this]{canvas_->setProperty("markerDragging",true);drive_->beginDrag();});
        connect(canvas_,&MapCanvas::markerDragged,this,[this](QPointF fraction){drive_->dragTo(geoPoint(fraction));});
        connect(canvas_,&MapCanvas::markerDragFinished,this,[this]{canvas_->setProperty("markerDragging",false);drive_->endDrag();});
        connect(navSpeed_,&QComboBox::currentIndexChanged,this,[this](int){drive_->setSpeedMultiplier(navSpeed_->currentData().toDouble());});
        connect(navLocation_,&QComboBox::currentIndexChanged,this,[this](int){updateNavigationControls();});
        menu_=new QMenu(this);menu_->setObjectName("mapMainMenu");menuButton->setMenu(menu_);
        datasets_=menu_->addMenu("选择已导入地图");datasets_->setObjectName("mapDatasetsMenu");
        auto* server=menu_->addAction("离线地图与在线地图…");server->setObjectName("mapServerPage");connect(server,&QAction::triggered,this,[this]{emit pageRequested("offline");});
        connect(menu_->addAction("导入地图…"),&QAction::triggered,this,[this]{emit pageRequested("import");});
        connect(menu_->addAction("算法与详细信息…"),&QAction::triggered,this,[this]{emit pageRequested("algorithms");});
        menu_->addSeparator();
        auto* fitAction=menu_->addAction("显示当前区域");fitAction->setObjectName("fitRoadNetwork");connect(fitAction,&QAction::triggered,this,&MapPage::fit);
        auto* results=menu_->addAction("查看路线");results->setObjectName("fitNavigationResult");connect(results,&QAction::triggered,this,&MapPage::fitResults);
        connect(menu_->addAction("放大　+"),&QAction::triggered,this,[this]{zoom(.8);});
        connect(menu_->addAction("缩小　−"),&QAction::triggered,this,[this]{zoom(1.25);});
        // Route mode: General (all routable ways) / Driving (Navit car profile roads).
        auto* routeMode=menu_->addMenu("路线模式");routeMode->setObjectName("mapRouteModeMenu");
        auto* routeGroup=new QActionGroup(routeMode);routeGroup->setExclusive(true);
        for(const auto& [label,name,mode]:{std::tuple{"一般模式","routeModeGeneral",app::RouteMode::General},std::tuple{"行车模式","routeModeDriving",app::RouteMode::Driving}}){
            auto* action=routeMode->addAction(QString::fromUtf8(label));action->setObjectName(name);action->setCheckable(true);
            action->setChecked(mode==flow_->routeMode());routeGroup->addAction(action);
            connect(action,&QAction::triggered,this,[this,mode=mode]{
                flow_->setRouteMode(mode);
                // An existing A-B pair is re-planned under the new mode.
                if(map_&&flow_->startPoint()&&flow_->endPoint()&&!flow_->busy())plan();
            });
        }
        // Route algorithm: same routes, different speed and memory; for both route modes.
        auto* algorithmMenu=menu_->addMenu("路径规划算法");algorithmMenu->setObjectName("mapRouteAlgorithmMenu");algorithmMenu_=algorithmMenu;menu_->setToolTipsVisible(true);
        auto* algorithmGroup=new QActionGroup(algorithmMenu);algorithmGroup->setExclusive(true);
        for(const auto& [label,name,algorithm]:{std::tuple{"CH（收缩层次）","routeAlgorithmCh",app::RouteAlgorithm::ContractionHierarchy},
                std::tuple{"双向 A*","routeAlgorithmBidirectional",app::RouteAlgorithm::BidirectionalAStar},std::tuple{"A*","routeAlgorithmAStar",app::RouteAlgorithm::AStar}}){
            auto* action=algorithmMenu->addAction(QString::fromUtf8(label));action->setObjectName(name);action->setCheckable(true);
            action->setChecked(algorithm==flow_->routeAlgorithm());algorithmGroup->addAction(action);
            connect(action,&QAction::triggered,this,[this,algorithm=algorithm]{
                if(algorithm==flow_->routeAlgorithm()) return;
                flow_->setRouteAlgorithm(algorithm);
                // An existing A-B pair is planned again with the new algorithm, once it is
                // ready. A running navigation goes on: its next reroute uses it.
                replanWhenReady_=!flow_->routeKernelReady();
                if(!replanWhenReady_) replan();
            });
        }
        connect(flow_,&app::NavigationWorkflow::routeKernelFinished,this,[this](bool ready){if(std::exchange(replanWhenReady_,false)&&ready)replan();});
        // Clarity = tile render density (1x / 1.5x / 2x); kept for this session.
        auto* clarity=menu_->addMenu("地图清晰度");clarity->setObjectName("mapClarityMenu");
        auto* clarityGroup=new QActionGroup(clarity);clarityGroup->setExclusive(true);
        for(const auto& [label,name,level]:{std::tuple{"高",  "mapClarityHigh",MapClarity::High},std::tuple{"中","mapClarityMedium",MapClarity::Medium},std::tuple{"低","mapClarityLow",MapClarity::Low}}){
            auto* action=clarity->addAction(QString::fromUtf8(label));action->setObjectName(name);action->setCheckable(true);
            action->setChecked(level==pyramid_.clarity());clarityGroup->addAction(action);
            connect(action,&QAction::triggered,this,[this,level=level]{pyramid_.setClarity(level);if(map_)loadVisible();});
        }
        gpuAction_=menu_->addAction("GPU 渲染");gpuAction_->setObjectName("mapGpuRendering");gpuAction_->setCheckable(true);
        connect(gpuAction_,&QAction::triggered,this,[this](bool on){applyGpu(on);emit gpuRenderingChanged(on);});
        layerMenu_=menu_->addMenu("图层");layerMenu_->setObjectName("mapLayerMenu");layerMenu_->setToolTipsVisible(true);
        auto* layers=new QActionGroup(layerMenu_);layers->setExclusive(true);
        flatLayer_=layerMenu_->addAction("平面图层");flatLayer_->setObjectName("mapFlatLayer");
        cityLayer_=layerMenu_->addAction("3D 城市图层");cityLayer_->setObjectName("map3dLayer");
        cityLayer_->setToolTip("放大到街区后显示 3D 建筑，缩小时显示平面地图。按住 Ctrl 拖动（或 Shift+方向键）可旋转和倾斜");
        for(auto* layer:{flatLayer_,cityLayer_}){layer->setCheckable(true);layers->addAction(layer);connect(layer,&QAction::triggered,this,[this,layer]{chooseCity(layer==cityLayer_);});}
        flatLayer_->setChecked(true);styleLayerButton();
        connect(layerButton_,&QPushButton::clicked,this,[this]{
            const auto size=layerMenu_->sizeHint();layerMenu_->popup(layerButton_->mapToGlobal(QPoint(-size.width()-8,layerButton_->height()-size.height())));});
        connect(menu_->addAction("清除起终点与路线"),&QAction::triggered,flow_,&app::NavigationWorkflow::clearEndpoints);
        // Track points (right-click "设为轨迹点"): export as CSV, or FMM/HMM map matching.
        menu_->addSeparator();
        exportTrack_=menu_->addAction("导出轨迹点…");exportTrack_->setObjectName("exportTrackPoints");
        connect(exportTrack_,&QAction::triggered,this,&MapPage::exportTrack);
        matchTrack_=menu_->addAction("进行地图匹配");matchTrack_->setObjectName("matchTrackPoints");
        connect(matchTrack_,&QAction::triggered,flow_,&app::NavigationWorkflow::matchTrackPoints);
        clearTrack_=menu_->addAction("清除轨迹点");clearTrack_->setObjectName("clearTrackPoints");
        connect(clearTrack_,&QAction::triggered,flow_,&app::NavigationWorkflow::clearTrackPoints);
        cancel_=menu_->addAction("取消当前计算");connect(cancel_,&QAction::triggered,flow_,&app::NavigationWorkflow::cancel);
        menu_->addSeparator();onlyMap_=menu_->addAction("仅显示地图　Ctrl+M");onlyMap_->setCheckable(true);
        connect(onlyMap_,&QAction::triggered,this,&MapPage::toggleMapOnlyRequested);
        connect(menu_->addAction("切换明暗主题"),&QAction::triggered,this,[this]{theme_.setDark(!theme_.isDark());});
        connect(menu_,&QMenu::aboutToShow,this,[this]{onlyMap_->setChecked(window()->property("mapOnly").toBool());refreshDatasets();updateTrackActions();});
        connect(plan_,&QPushButton::clicked,this,&MapPage::plan);
        auto* planShortcut=new QShortcut(QKeySequence("Ctrl+Return"),this);planShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(planShortcut,&QShortcut::activated,this,&MapPage::plan);
        connect(canvas_,&MapCanvas::zoomed,this,&MapPage::zoom);
        connect(canvas_,&MapCanvas::panned,this,[this](QPointF delta,QPointF at) {
            if(!map_) return;
            stopFollow();const auto view=camera();if(at.isNull()) at=QPointF(view.size.width()/2.,view.size.height()/2.);
            if(view.flat()) view_.translate(delta.x()*view.view.width(),delta.y()*view.view.height());
            else view_.translate(view.ground(at+QPointF(delta.x()*view.size.width(),-delta.y()*view.size.height()))-view.ground(at));
            clampView();schedule();regionTimer_.start();
        });
        connect(canvas_,&MapCanvas::orbited,this,[this](QPointF pixels) {
            if(!map_||!tilted_) return;
            if(tiltTimer_.isActive())endTilt();
            // While following, the direction is the vehicle's; only the tilt is free.
            if(following_){followPitch_=std::clamp(followPitch_-pixels.y()*.25,kMinTilt,MapCamera::kMaxPitch);return;}
            bearing_=std::fmod(bearing_+pixels.x()*.35+360,360);pitch_=std::clamp(pitch_-pixels.y()*.25,kMinTilt,MapCamera::kMaxPitch);
            cityPitch_=pitch_;cityBearing_=bearing_;
            schedule();regionTimer_.start();
        });
        connect(canvas_,&MapCanvas::groundFailed,this,[this](const QString& error){setCity(false,true);workflowStatus_="3D 城市图层不可用："+error;noticeTimer_.start();updateNotice();});
        connect(&buildings_,&BuildingStore::ready,this,[this]{schedule();});
        connect(&buildings_,&BuildingStore::statusChanged,this,[this](const QString& text){buildingStatus_=text;updateNotice();});
        connect(canvas_,&MapCanvas::clicked,this,[this](QPointF f){
            if(!map_) return;
            const int hit=poiAt({f.x()*canvas_->width(),f.y()*canvas_->height()});
            if(hit>=0){selectPoi(hit);return;}
            if(selectedPoi_>=0){selectedPoi_=-1;poiInfo_->hide();schedule();}
            flow_->acceptMapPoint(geoPoint(f));});
        connect(canvas_,&MapCanvas::menuRequested,this,[this](QPoint position){
            const int hit=poiAt(position);
            if(hit>=0) showPoiMenu(hit); else showPointMenu(position);});
        connect(canvas_,&MapCanvas::resized,this,[this]{clampView();placeNavigationPanel();schedule();regionTimer_.start();});
        connect(flow_,&app::NavigationWorkflow::changed,this,&MapPage::sync);
        connect(&pyramid_,&TilePyramid::statusChanged,this,[this](const QString& text){
            if(following_&&text==TilePyramid::preparingText()) return; // reloads all the time while driving
            regionStatus_=text;updateNotice();});
        connect(&pyramid_,&TilePyramid::labelsReady,this,[this](QVector<SceneLabel> labels){canvas_->setProperty("sceneLabelCount",int(labels.size()));labels_.setLabels(std::move(labels));schedule();});
        connect(&pyramid_,&TilePyramid::frameReady,this,[this](QImage image,QRectF view,PyramidStats stats){
            pyramidBase_=image;pyramidView_=view;++pyramidRevision_;pyramidComplete_=stats.complete;
            regionStatus_=stats.roads?QString():QString("当前范围没有已导入道路");updateNotice();
            canvas_->setProperty("tileZoom",stats.zoom);canvas_->setProperty("tileCount",stats.tiles);
            canvas_->setProperty("roadCount",stats.roads);
            canvas_->setProperty("tileCacheHits",stats.hits);canvas_->setProperty("parentTiles",stats.parents);
            schedule();
        });
        connect(&theme_,&Theme::changed,this,[this]{pyramidBase_={};schedule();regionTimer_.start();});
        debounce_.setSingleShot(true);debounce_.setInterval(30);connect(&debounce_,&QTimer::timeout,this,&MapPage::render);
        regionTimer_.setSingleShot(true);regionTimer_.setInterval(180);connect(&regionTimer_,&QTimer::timeout,this,&MapPage::loadVisible);
        clock_.start();followTimer_.setInterval(33);followTimer_.setTimerType(Qt::PreciseTimer);connect(&followTimer_,&QTimer::timeout,this,&MapPage::followStep);
        tiltTimer_.setInterval(16);tiltTimer_.setTimerType(Qt::PreciseTimer);connect(&tiltTimer_,&QTimer::timeout,this,&MapPage::tiltStep);
        labelTimer_.setSingleShot(true);labelTimer_.setInterval(int(SceneLabels::kReplaceSeconds*1000)+20);
        connect(&labelTimer_,&QTimer::timeout,this,[this]{if(!camera().flat())canvas_->setViewport(camera(),mapColors(theme_.isDark()).land);});
        noticeTimer_.setSingleShot(true);noticeTimer_.setInterval(6000);connect(&noticeTimer_,&QTimer::timeout,this,[this]{workflowStatus_.clear();updateNotice();});
        setupGpu();
        sync();refreshDatasets();schedule();
    }
    ~MapPage() override {
        delete drive_;drive_=nullptr;
        if(watcher_) watcher_->waitForFinished();
        if(catalog_) catalog_->waitForFinished();
        if(poiSearch_) {poiCancel_->store(true);poiSearch_->waitForFinished();}
    }
public slots:
    // 1 号（第 4 次作业）：供应用层（收藏/历史/语音指令）调用的入口；与地图按钮走同一流程。
    // 有起终点时规划（需要时）并开始导航；返回 false 表示条件不满足（无地图/无起终点/计算中）。
    bool navigateNow() {
        if(!map_||flow_->busy()||!flow_->startPoint()||!flow_->endPoint()) return false;
        if(drive_->active()) drive_->stop();
        navigate();return true;
    }
    // 语音“重新规划”：导航中从当前匹配位置（无匹配时用起点）重新规划到终点并继续导航。
    bool rerouteNow() {
        if(!map_||flow_->busy()||!flow_->endPoint()||!canNavigate()) return false;
        if(drive_->active()&&!drive_->arrived()) {
            const auto from=drive_->matchedPosition()?drive_->matchedPosition():drive_->truePosition();
            drive_->stop();
            if(from) flow_->setEndpoint(true,*from);
        }
        if(!flow_->startPoint()) return false;
        flow_->stopNavigation();navigateAfterPlan_=true;plan();
        if(!flow_->busy()) navigateAfterPlan_=false;
        return true;
    }
    // 删除本地数据集（数据导入页）时由应用层调用：瓦片缓存目录须在删除数据文件之前取得。
    QString tileCacheDirectory(const p1::app::ImportResult& entry) const {return pyramid_.cacheDirectory(entry);}
    void discardTileCache(const QString& directory) {pyramid_.discardCache(directory);}
    void zoomIn() {zoom(.8);}
    void zoomOut() {zoom(1.25);}
    bool hasMap() const {return map_!=nullptr;}
    // 语音控制按钮（应用层接入语音服务后调用）：available=false 时按钮禁用并以 reason 作提示。
    void setVoiceControlAvailable(bool available, const QString& reason=QString()) {
        voiceButton_->show();voiceButton_->setEnabled(available);
        voiceButton_->setToolTip(available?voiceIdleTip():QStringLiteral("语音控制不可用：")+reason);
    }
    // 聆听中按钮改为品牌色实底，再点一下结束聆听。
    void setVoiceListening(bool listening) {
        if(voiceListening_==listening) return;
        voiceListening_=listening;
        voiceButton_->setAccessibleName(listening?QStringLiteral("结束语音输入"):QStringLiteral("语音控制"));
        voiceButton_->setToolTip(listening?QStringLiteral("正在聆听，说完后再点一下结束"):voiceIdleTip());
        styleVoiceButton();
    }
    bool voiceListening() const {return voiceListening_;}
    // 语音地点指令用的查询与操作（1 号，第 4 次作业）。
    // 当前位置：导航中为车辆（地图匹配位置优先），否则为最近一次系统定位；都没有时为无效 QVariant（不用起点代替）。
    QVariant currentPosition() const {
        if(drive_->active()&&!drive_->arrived()) {
            if(const auto p=drive_->matchedPosition()) return *p;
            if(const auto p=drive_->truePosition()) return *p;
        }
        if(mine_) return mine_->geo;
        return {};
    }
    QVariant viewCenter() const {if(!map_) return {};return geoPoint({.5,.5});}
    bool navigationActive() const {return drive_->active()&&!drive_->arrived();}
    bool navigationPaused() const {return drive_->paused();}
    QString navigationHandle() const {return drive_->navigationHandle();}
    // 语音确认条；回答经 confirmationAnswered 发出。
    void askConfirmation(const QString& question) {confirmText_->setToolTip(question);confirmText_->setAccessibleName(question);confirm_->show();placeNavigationPanel();}
    void closeConfirmation() {confirm_->hide();}
    // 定位到我的位置；asStart=true 时把结果设为起点（导航中不改），结果经 myLocationFound/myLocationFailed 通知。
    bool locateMeNow(bool asStart) {if(!map_) return false;locateAsStart_=asStart;locateMe();return true;}
    // 只规划不导航（起终点都有、未在计算时）。
    bool planNow() {if(!map_||flow_->busy()||!flow_->startPoint()||!flow_->endPoint()) return false;plan();return true;}
    bool showRoute() {if(!routeReady()) return false;fitResults();return true;}
    // 与菜单“路线模式”相同：更新选中项、工作流模式，并按新模式重新规划已有起终点。
    void applyRouteMode(bool driving) {
        if(auto* action=findChild<QAction*>(driving?"routeModeDriving":"routeModeGeneral")) action->trigger();
    }
    // 语音状态/识别结果显示在地图提示区，6 秒后消退。
    void showVoiceStatus(const QString& text) {workflowStatus_=text;noticeTimer_.stop();updateNotice();noticeTimer_.start();}
    // 已保存的 GPU 渲染偏好；没有 GPU 时保持关闭，不改写偏好。
    void setGpuRendering(bool on) {applyGpu(on);}
signals:
    void confirmationAnswered(bool yes);
    // 用户在地图菜单切换 GPU 渲染。
    void gpuRenderingChanged(bool on);
    // 点击地图语音按钮（开始或结束一次语音输入）。
    void voiceControlRequested();
    // locateMeNow(true) 的结果：startSet 表示已设为起点；approximate 为 IP 城市级定位。
    void myLocationFound(QPointF geo, bool startSet, bool approximate);
    void myLocationFailed(const QString& reason);
    void framePublished();
    void pageRequested(const QString& id);
    void toggleMapOnlyRequested();
    void poiResultsReady();
    // 1 号（第 4 次作业）：右键“收藏此地点”/兴趣点“收藏”；x=经度, y=纬度。名称由应用层对话框确认。
    void favoriteRequested(QPointF geo, const QString& suggestedName);
private:
    static QString voiceIdleTip() {return QStringLiteral("语音控制：点一下后说出指令，如“开始导航”“导航到公司”“重新规划”“放大”“还有多远”");}
    // 麦克风图标：空闲为品牌色线条；聆听中为品牌色实底 + onPrimary 线条。
    void styleVoiceButton() {
        const auto& c=theme_.colors();const QColor ink(voiceListening_?c.onPrimary:c.primary);
        QIcon mic;
        for(int size:{24,48}) {
            QPixmap pixmap(size*2,size*2);pixmap.setDevicePixelRatio(2);pixmap.fill(Qt::transparent);
            QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);p.scale(size/24.,size/24.);
            p.setPen(QPen(ink,2.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(8.5,2.5,7,12),3.5,3.5);
            p.drawArc(QRectF(5,6,14,12),180*16,180*16);
            p.drawLine(QPointF(12,18),QPointF(12,21.5));p.drawLine(QPointF(8.5,21.5),QPointF(15.5,21.5));
            p.end();mic.addPixmap(pixmap);
        }
        voiceButton_->setIcon(mic);
        const QString box="padding:0;min-width:42px;max-width:42px;min-height:42px;max-height:42px;";
        voiceButton_->setStyleSheet(voiceListening_
            ?QString("QPushButton#voiceControlButton{%1background:%2;border:1px solid %2;}QPushButton#voiceControlButton:hover{background:%3;}"
                     "QPushButton#voiceControlButton:focus{border:2px solid %4;}").arg(box,c.primary,c.primaryHover,c.focus)
            :QString("QPushButton#voiceControlButton{%1}").arg(box));
    }
    // Stacked sheets; filled with the brand colour while the 3D city is chosen.
    void styleLayerButton() {
        const auto& c=theme_.colors();const QColor ink(city_?c.onPrimary:c.primary);
        QIcon icon;
        for(int size:{24,48}) {
            QPixmap pixmap(size*2,size*2);pixmap.setDevicePixelRatio(2);pixmap.fill(Qt::transparent);
            QPainter p(&pixmap);p.setRenderHint(QPainter::Antialiasing);p.scale(size/24.,size/24.);
            p.setPen(QPen(ink,2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
            p.drawPolygon(QPolygonF({{12,3},{21,8},{12,13},{3,8}}));
            p.drawPolyline(QPolygonF({{3,12.2},{12,17.2},{21,12.2}}));p.drawPolyline(QPolygonF({{3,16.4},{12,21.4},{21,16.4}}));
            p.end();icon.addPixmap(pixmap);
        }
        layerButton_->setIcon(icon);
        const QString box="padding:0;min-width:42px;max-width:42px;min-height:42px;max-height:42px;";
        layerButton_->setStyleSheet(city_
            ?QString("QPushButton#mapLayerButton{%1background:%2;border:1px solid %2;}QPushButton#mapLayerButton:hover{background:%3;}"
                     "QPushButton#mapLayerButton:focus{border:2px solid %4;}").arg(box,c.primary,c.primaryHover,c.focus)
            :QString("QPushButton#mapLayerButton{%1}").arg(box));
        const auto name=city_?QStringLiteral("图层：3D 城市"):QStringLiteral("图层：平面");layerButton_->setAccessibleName(name);layerButton_->setToolTip(name+QStringLiteral("，点击切换"));
    }
    QPointF geoPoint(QPointF fraction) const {
        const auto view=camera();return mapUnproject(view.ground({fraction.x()*view.size.width(),fraction.y()*view.size.height()}));
    }
    void locateMe() {
        if(!map_) {workflowStatus_=QStringLiteral("请先导入并加载地图，再定位到我的位置");canvas_->setProperty("myLocationError",workflowStatus_);
            noticeTimer_.stop();updateNotice();return;}
        // Real navigation already knows where we are: use its latest fix directly.
        if(drive_->real()&&!drive_->recentFixes().isEmpty()){const auto& fix=drive_->recentFixes().back();
            app::LocatedPosition p;p.latitudeDeg=fix.latitudeDeg;p.longitudeDeg=fix.longitudeDeg;p.accuracyM=fix.horizontalAccuracyM;p.provider="GeoClue2";
            showMyLocation(p);return;}
        locate_->setEnabled(false);canvas_->setProperty("myLocationError",QString());locator_->locate();
    }
    void showMyLocation(const app::LocatedPosition& p) {
        locate_->setEnabled(true);
        const bool ip=p.method==app::LocatedPosition::Method::Ip;
        const QPointF geo(p.longitudeDeg,p.latitudeDeg);
        canvas_->setProperty("myLocationMethod",ip?QStringLiteral("ip"):QStringLiteral("system"));
        canvas_->setProperty("myLocationProvider",p.provider);
        canvas_->setProperty("myLocationAccuracyM",p.accuracyM.value_or(qQNaN()));
        // IP (city level): the located point becomes the route start (A marker), no position dot or
        // range circle. Not while navigating: changing the start would stop the navigation.
        const bool navigating=drive_->active()&&!drive_->arrived();
        if(ip) {mine_.reset();if(!navigating){flow_->setEndpoint(true,geo);myStart_=geo;}}
        else mine_=UserFix{geo,p.accuracyM.value_or(0.0),false};
        // 语音“定位我的位置/从这里出发”：系统定位结果也设为起点（导航中不改起点）。
        const bool asStart=std::exchange(locateAsStart_,false);
        if(asStart&&!ip&&!navigating) flow_->setEndpoint(true,geo);
        canvas_->setProperty("myLocationIsStart",ip&&!navigating);
        stopFollow();view_.moveCenter(mapProject(geo));clampView();schedule();regionTimer_.start();
        const QString accuracy=p.accuracyM?(*p.accuracyM>=1000?QStringLiteral("%1 km").arg(*p.accuracyM/1000,0,'f',1):QStringLiteral("%1 m").arg(*p.accuracyM,0,'f',0)):QStringLiteral("未知");
        workflowStatus_=ip?QStringLiteral("已按 IP 定位%1（%2，城市级，可能偏差数公里）%3").arg(p.place.isEmpty()?QString():QStringLiteral("到 ")+p.place,p.provider,
                               navigating?QStringLiteral("；导航中，未修改起点"):QStringLiteral("，已设为起点"))
                           :QStringLiteral("已定位到我的位置（系统定位，精度约 %1）").arg(accuracy);
        if(ip&&!locator_->systemProblem().isEmpty()) workflowStatus_+=QStringLiteral("；系统定位：")+locator_->systemProblem();
        lastStatus_=flow_->status();  // keep this message instead of the workflow's endpoint prompt
        noticeTimer_.stop();updateNotice();noticeTimer_.start();
        if(asStart) emit myLocationFound(geo,!navigating,ip);
    }
    void updateNotice() {canvas_->setNotice(!regionStatus_.isEmpty()?regionStatus_:!buildingStatus_.isEmpty()?buildingStatus_:workflowStatus_);}
    MapCamera camera() const {
        return {aspectView(view_.isValid()?view_:QRectF(-500,-500,1000,1000),canvas_->size()),canvas_->size(),pitch_,bearing_};
    }
    // A layer picked by the user. Flat while driving: later navigations of this run stay flat.
    void chooseCity(bool on) {
        if(on)autoTilt_=true;else if(drive_->active())autoTilt_=false;
        setCity(on);
    }
    // The 3D city layer; needs GPU rendering. It tilts only while the map is close enough
    // for buildings; further out it is the flat map.
    void setCity(bool on,bool atOnce=false) {
        on=on&&canvas_->gpuActive()&&(!map_||map_->info().buildings3d);const bool changed=on!=city_;if(!on)stopFollow();
        city_=on;(on?cityLayer_:flatLayer_)->setChecked(true);canvas_->setProperty("map3d",on);
        if(changed) {
            styleLayerButton();cityPitch_=followPitch_=kStartTilt;cityBearing_=0;labels_.invalidate();updateVehicle();
            if(on&&drive_&&drive_->active()){startFollow();return;}
            if(on&&map_&&!closeEnough()){workflowStatus_="放大地图后显示 3D 建筑";noticeTimer_.start();updateNotice();}
        }
        if(changed)schedule();
        if(atOnce&&!on&&(tilted_||pitch_!=0||bearing_!=0)){tilted_=false;endTilt();}
    }
    static double levelOf(double pixelsPerMetre) {return std::log2(40075016.68557849*pixelsPerMetre/256);}
    bool closeEnough() const {return levelOf(camera().pixelsPerMetre())>=BuildingStore::kMinViewZoom-(tilted_?kLevelSlack:0);}
    // The 3D city is tilted from the level that has buildings; called whenever the view changes.
    void updateTilt() {
        if(following_) return;
        const bool wanted=city_&&map_&&closeEnough();if(wanted==tilted_) return;
        tilted_=wanted;startTilt();
    }
    void startTilt() {tiltFrom_=pitch_;turnFrom_=bearing_;tiltStart_=now();if(!tiltTimer_.isActive())tiltTimer_.start();canvas_->setProperty("map3dShown",tilted_);}
    void tiltStep() {
        const double x=(now()-tiltStart_)/.35;if(x>=1){endTilt();return;}
        const double t=x*x*(3-2*x),pitch=tilted_?cityPitch_:0,turn=std::remainder((tilted_?cityBearing_:0)-turnFrom_,360.);
        pitch_=tiltFrom_+(pitch-tiltFrom_)*t;bearing_=std::fmod(turnFrom_+turn*t+360,360);showView();render();
    }
    void endTilt() {
        tiltTimer_.stop();pitch_=tilted_?cityPitch_:0;bearing_=tilted_?cityBearing_:0;canvas_->setProperty("map3dShown",tilted_);
        showView();render();regionTimer_.start();
    }
    bool routeReady() const {return flow_->state().route.size()>=2;}
    void navigate() {
        if(flow_->busy()||!flow_->startPoint()||!flow_->endPoint()) return;
        if(routeReady()) {startNavigation();return;}
        // Stop the algorithm-page replay first: its "stopped" update would
        // otherwise arrive (not busy) before planning starts and clear the flag.
        flow_->stopNavigation();
        navigateAfterPlan_=true;plan();
        if(!flow_->busy()) navigateAfterPlan_=false;
    }
    // Real positioning source, created on first use and kept for the page (GeoClue2 needs a D-Bus build).
    contracts::LocationSource* realLocation() {
#ifdef P1_GEOCLUE2_AVAILABLE
        if(!realLocation_) {auto* source=new pal::GeoClue2LocationSource(this);source->setObjectName("geoclue2Location");realLocation_=source;}
#endif
        return realLocation_;
    }
    bool realSelected() const {return navLocation_->currentData().toBool();}
    // Buttons follow what the open map supports; the tooltip gives the reason.
    void applyCapabilities() {
        const auto info=map_?map_->info():app::MapInfo{};const auto reason=info.limitation;
        algorithmMenu_->setEnabled(info.routeAlgorithms);algorithmMenu_->menuAction()->setToolTip(info.routeAlgorithms?QString():reason);
        if(!info.buildings3d) setCity(false,true);
        cityLayer_->setEnabled(canvas_->gpuActive()&&info.buildings3d);
        cityLayer_->setText(!info.buildings3d?QStringLiteral("3D 城市图层（%1）").arg(reason):canvas_->gpuActive()?QStringLiteral("3D 城市图层"):QStringLiteral("3D 城市图层（需要 GPU 渲染）"));
        canvas_->setProperty("mapName",info.name);
        updateNavigationControls();updateTrackActions();
    }
    bool canNavigate() const {return map_&&map_->info().navigation;}
    void startNavigation() {
        if(!routeReady()) return;
        if(!canNavigate()) {fitResults();workflowStatus_=map_?map_->info().limitation:QString();noticeTimer_.stop();updateNotice();noticeTimer_.start();return;}
        drive_->setSpeedMultiplier(navSpeed_->currentData().toDouble());
        const bool started=realSelected()?drive_->startReal(realLocation()):drive_->start();
        if(!started) {workflowStatus_=drive_->lastError();noticeTimer_.stop();updateNotice();}
        else if(!city_&&autoTilt_&&canvas_->gpuActive()){follow_.resetZoom();setCity(true);} // glides from the current view
        else if(city_){vehicle_.reset();vehicleAt_.reset();updateVehicle();follow_.resetZoom();startFollow();}
        else fitResults();
        updateNavigationControls();schedule();
    }
    void stopNavigation() {drive_->stop();updateNavigationControls();schedule();}
    double now() const {return clock_.nsecsElapsed()/1e9;}
    // 3D navigation: the icon moves smoothly, and the camera follows it until the user moves the map.
    void updateVehicle() {
        const bool shown=city_&&drive_&&drive_->active();
        if(!shown){stopFollow();vehicle_.reset();pose_.reset();vehicleAt_.reset();followTimer_.stop();updateFollowButton();return;}
        const auto& route=flow_->state().route;const auto& snapshot=drive_->snapshot();
        vehicle_.setRoute(route,now());
        std::optional<QPointF> at;double bearing=0;std::optional<RouteSplit> split;
        if(snapshot&&snapshot->currentPosition){const auto& p=*snapshot->currentPosition;at=QPointF(p.coordinate.longitudeDeg,p.coordinate.latitudeDeg);bearing=p.bearingDeg.value_or(0);
            if(snapshot->remainingDistanceM&&drive_->matchedDistanceToRouteM().value_or(0)<=SimulatedDrive::kRejoinRouteM)split=splitRoute(route,*at,*snapshot->remainingDistanceM);}
        else if(route.size()>=2){at=route.front();const auto d=mapProject(route[1])-mapProject(route[0]);bearing=std::atan2(d.x(),d.y())*180/std::acos(-1.);split=RouteSplit{0,route.front()};}
        if(at&&at!=vehicleAt_){vehicleAt_=at;vehicle_.add(*at,split,bearing,now());}
        if(!followTimer_.isActive())followTimer_.start();
    }
    void startFollow() {
        if(!city_||!drive_||!drive_->active()) return;
        tiltTimer_.stop();following_=tilted_=closeUp_=true;followTilt_=followPitch_;follow_.start(camera(),now());regionTimer_.stop();updateFollowButton();
    }
    void stopFollow() {
        if(!following_) return;
        following_=false;cityPitch_=followPitch_;cityBearing_=bearing_;tilted_=true;updateFollowButton();regionTimer_.start();
        startTilt(); // settles an unfinished movement
    }
    void updateFollowButton() {
        recenter_->setVisible(city_&&drive_&&drive_->active()&&!following_);canvas_->setProperty("navigationFollowing",following_);
    }
    void followStep() {
        if(!map_||!canvas_->isVisible()||canvas_->width()<2) return;
        const auto pose=vehicle_.pose(now());if(!pose) return;
        const auto near=[](double a,double b,double limit){return std::abs(a-b)<limit;};
        bool moved=!pose_||QLineF(pose->world,pose_->world).length()>.02||!near(pose->bearing,pose_->bearing,.02);pose_=pose;
        // The map stands still while the user drags the vehicle on it.
        if(following_&&canvas_->draggingMarker())follow_.start(camera(),now());
        else if(following_) {
            const auto& snapshot=drive_->snapshot();const double speed=snapshot&&snapshot->currentPosition?snapshot->currentPosition->speedMps.value_or(0):0;
            const double metres=std::cos(mapUnproject(pose->world).y()*std::acos(-1.)/180.);
            // Zoomed out it is a flat map that still turns with the vehicle.
            if(follow_.scale()>0)closeUp_=levelOf(metres/follow_.scale())>=BuildingStore::kMinViewZoom-(closeUp_?kLevelSlack:0);
            const double step=now()-steppedAt_;steppedAt_=now();
            followTilt_+=((closeUp_?followPitch_:.05)-followTilt_)*(1-std::exp(-std::clamp(step,0.,1.)/.12));canvas_->setProperty("map3dShown",closeUp_);
            const auto before=camera(),next=follow_.update(*pose,speed,metres,followTilt_,canvas_->size(),now());
            view_=next.view;pitch_=next.pitch;bearing_=next.bearing;
            moved=moved||QLineF(before.view.center(),view_.center()).length()>.02||!near(before.view.width(),view_.width(),.05)||!near(before.pitch,pitch_,.02)||!near(before.bearing,bearing_,.02);
            // Load the next piece of the map before the edge comes into view.
            const double margin=90/next.pixelsPerMetre(),scale=next.pixelsPerMetre()/coveredScale_;
            if(!covered_.contains(next.footprint().boundingRect().adjusted(-margin,-margin,margin,margin))||scale>1.42||scale<.7)
                if(now()-loadedAt_>.25)loadVisible();
        }
        if(!moved&&!stale_) return; // standing still
        stale_=false;showView();render();
    }
    void updateDragHandle() {
        if(!map_||!drive_||!drive_->active()||drive_->arrived()||canvas_->width()<2) {canvas_->setDragHandles({});return;}
        const auto view=camera();QVector<QPointF> handles;
        auto add=[&](std::optional<QPointF> geo){if(geo)handles.append(view.screen(mapProject(*geo)));};
        if(pose_)handles.append(view.screen(pose_->world));else add(drive_->matchedPosition());
        add(drive_->truePosition());
        canvas_->setDragHandles(handles);
    }
    void placeNavigationPanel() {
        const auto centre=[this](QWidget* panel,int bottom){panel->adjustSize();panel->move(std::max(8,(canvas_->width()-panel->width())/2),std::max(8,bottom-panel->height()));};
        const bool navigation=navPanel_&&navPanel_->isVisible();
        if(navigation) centre(navPanel_,canvas_->height()-24);
        if(confirm_&&!confirm_->isHidden()) {
            confirmText_->setText(confirmText_->fontMetrics().elidedText(confirmText_->toolTip(),Qt::ElideMiddle,std::max(160,canvas_->width()-280)));centre(confirm_,navigation?navPanel_->y()-12:canvas_->height()-24);confirm_->raise();}
    }
    void updateNavigationControls() {
        const bool active=drive_->active();
        navPanel_->setVisible(active||routeReady());
        canvas_->setProperty("navigationActive",active);
        const auto& fixes=drive_->recentFixes();
        canvas_->setProperty("gpsFixCount",int(fixes.size()));
        canvas_->setProperty("gpsPublished",drive_->fixCount());
        if(!fixes.isEmpty()){const auto& last=fixes.back();
            canvas_->setProperty("gpsLatestErrorM",std::hypot(last.errorEastM,last.errorNorthM));
            canvas_->setProperty("gpsLatestAccuracyM",last.horizontalAccuracyM);
            canvas_->setProperty("gpsLatestLatitude",last.latitudeDeg);canvas_->setProperty("gpsLatestLongitude",last.longitudeDeg);}
        const auto truth=drive_->truePosition();const auto matched=drive_->matchedPosition();
        canvas_->setProperty("truthLongitude",truth?truth->x():qQNaN());canvas_->setProperty("truthLatitude",truth?truth->y():qQNaN());
        canvas_->setProperty("truthOnRoute",drive_->onRoute());
        canvas_->setProperty("matchedLongitude",matched?matched->x():qQNaN());canvas_->setProperty("matchedLatitude",matched?matched->y():qQNaN());
        canvas_->setProperty("matchedDistanceToRouteM",drive_->matchedDistanceToRouteM().value_or(qQNaN()));
        canvas_->setProperty("rerouteCount",drive_->rerouteCount());
        canvas_->setProperty("navigationPhase",drive_->phase());
        if(!navPanel_->isVisible()) {placeNavigationPanel();return;}
        const bool arrived=drive_->arrived();
        // Simulated vs real must stay explicit (design.md); pause/speed only apply to the simulation.
        const bool real=active?drive_->real()||(arrived&&realSelected()):realSelected();
        navSource_->setText(real?QStringLiteral("真实定位"):QStringLiteral("模拟导航"));
        // Choose the source while idle/arrived; during navigation the badge names it instead.
        const bool choosing=!active||arrived;
        navLocation_->setEnabled(choosing);navLocation_->setVisible(choosing);navSource_->setVisible(!choosing);
        navPause_->setVisible(!real);navSpeed_->setVisible(!real);
        canvas_->setProperty("navigationRealLocation",real);
        if(const auto status=drive_->sourceStatus()) canvas_->setProperty("locationStatus",int(*status));
        navState_->setToolTip(drive_->sourceError());
        navStart_->setText(arrived?QStringLiteral("重新导航"):QStringLiteral("开始导航"));
        navStart_->setEnabled(canNavigate()&&!flow_->busy()&&routeReady()&&(!active||arrived));
        navStart_->setToolTip(canNavigate()||!map_?QString():map_->info().limitation);
        navPause_->setEnabled(active&&!arrived);
        navStop_->setEnabled(active);
        navPause_->setText(drive_->paused()?QStringLiteral("继续"):QStringLiteral("暂停"));
        navState_->setText(canNavigate()||!map_?drive_->phase():QStringLiteral("只能查看路线"));
        const auto& snapshot=drive_->snapshot();
        canvas_->setProperty("navigationPaused",drive_->paused());
        canvas_->setProperty("navigationArrived",arrived);
        canvas_->setProperty("navigationSpeedMultiplier",drive_->speedMultiplier());
        canvas_->setProperty("navigationRemainingDistanceM",snapshot?snapshot->remainingDistanceM.value_or(qQNaN()):qQNaN());
        if(snapshot&&snapshot->currentPosition) {
            canvas_->setProperty("navigationLongitude",snapshot->currentPosition->coordinate.longitudeDeg);
            canvas_->setProperty("navigationLatitude",snapshot->currentPosition->coordinate.latitudeDeg);
            canvas_->setProperty("navigationSpeedMps",snapshot->currentPosition->speedMps.value_or(0.0));
        }
        placeNavigationPanel();
    }
    void sync() {
        // A map was opened, replaced or closed (its dataset deleted).
        if(map_!=flow_->map()) {
            map_=flow_->map();labels_.clear();pyramidBase_={};regionStatus_.clear();
            if(map_) {
                pyramid_.setSource([map=map_](const QString& root,double density){return map->openTiles(root,density);});
                const auto local=map_->localData();
                if(local) buildings_.setDataset(local->dataset,local->roads,pyramid_.cacheDirectory(local->dataset));else buildings_.clear();
                closeSearch();applyCapabilities();fit();
            } else {
                navigateAfterPlan_=false;
                if(drive_->active()) drive_->stop();
                pyramid_.clearDataset();buildings_.clear();++pyramidRevision_;regionTimer_.stop();closeSearch();applyCapabilities();
            }
        }
        const auto route=flow_->state().route;
        updateNavigationControls();
        if(navigateAfterPlan_&&!flow_->busy()) {
            navigateAfterPlan_=false;
            if(flow_->lastResult().ok&&routeReady()) startNavigation();
        }
        const bool endpoints=flow_->startPoint().has_value()&&flow_->endPoint().has_value();
        plan_->setVisible(endpoints);navigate_->setVisible(endpoints&&!drive_->active());
        plan_->setEnabled(!flow_->busy());navigate_->setEnabled(!flow_->busy());cancel_->setEnabled(flow_->busy());updateTrackActions();
        canvas_->setProperty("trackPointCount",int(flow_->trackPoints().size()));
        if(lastStatus_!=flow_->status()) {
            lastStatus_=flow_->status();workflowStatus_=lastStatus_;noticeTimer_.stop();
            if(!flow_->busy()&&flow_->lastResult().ok) noticeTimer_.start();
            updateNotice();
        }
        schedule();
    }
    void plan() {if(!flow_->busy()&&flow_->startPoint()&&flow_->endPoint()) flow_->plan(*flow_->startPoint(),*flow_->endPoint());}
    void replan() {if(map_&&!flow_->state().route.isEmpty()&&!drive_->active()&&!flow_->liveNavigation().active)plan();}
    void updateTrackActions() {
        const auto count=flow_->trackPoints().size();
        exportTrack_->setEnabled(count>0);clearTrack_->setEnabled(count>0||(!flow_->state().liveTrail&&flow_->state().matched.size()>1));
        matchTrack_->setEnabled(map_&&map_->info().trackMatching&&count>=2&&!flow_->busy());
        matchTrack_->setToolTip(map_&&!map_->info().trackMatching?map_->info().limitation:QString());
        matchTrack_->setText(count>=2?QString("进行地图匹配（%1 个轨迹点）").arg(count):QStringLiteral("进行地图匹配（至少 2 个轨迹点）"));
    }
    void exportTrack() {
        if(flow_->trackPoints().isEmpty()) return;
        // Tests set "trackExportPath" to skip the file dialog.
        auto path=property("trackExportPath").toString();
        if(path.isEmpty()) path=QFileDialog::getSaveFileName(this,"导出轨迹点",QDir::home().filePath("track-points.csv"),"CSV (*.csv)");
        if(path.isEmpty()) return;
        if(!path.endsWith(".csv",Qt::CaseInsensitive)) path+=".csv";
        const auto error=flow_->exportTrackPoints(path);
        workflowStatus_=error.isEmpty()?QString("已导出 %1 个轨迹点：%2").arg(flow_->trackPoints().size()).arg(QDir::toNativeSeparators(path)):"导出轨迹点失败："+error;
        noticeTimer_.start();updateNotice();
    }
    void showPointMenu(QPoint position) {
        if(!map_) return;
        const QPointF point=geoPoint({double(position.x())/canvas_->width(),double(position.y())/canvas_->height()});
        if(std::abs(point.x())>180||std::abs(point.y())>85) return;
        auto* menu=new QMenu(canvas_);menu->setObjectName("mapPointMenu");menu->setAttribute(Qt::WA_DeleteOnClose);
        auto* start=menu->addAction("设为起点");start->setObjectName("setMapStart");
        auto* end=menu->addAction("设为终点");end->setObjectName("setMapEnd");
        auto* track=menu->addAction(QString("设为轨迹点（第 %1 个）").arg(flow_->trackPoints().size()+1));track->setObjectName("setTrackPoint");
        track->setEnabled(flow_->trackPoints().size()<app::NavigationWorkflow::kMaxTrackPoints);
        connect(track,&QAction::triggered,this,[this,point]{flow_->addTrackPoint(point);});
        connect(start,&QAction::triggered,this,[this,point]{flow_->setEndpoint(true,point);});
        connect(end,&QAction::triggered,this,[this,point]{flow_->setEndpoint(false,point);});
        menu->addSeparator();auto* route=menu->addAction("计算路线");route->setObjectName("planMapRoute");
        route->setEnabled(!flow_->busy()&&flow_->startPoint()&&flow_->endPoint());connect(route,&QAction::triggered,this,&MapPage::plan);
        auto* clear=menu->addAction("清除起终点与路线");connect(clear,&QAction::triggered,flow_,&app::NavigationWorkflow::clearEndpoints);
        menu->addSeparator();auto* favorite=menu->addAction("收藏此地点…");favorite->setObjectName("favoriteMapPoint");
        connect(favorite,&QAction::triggered,this,[this,point]{emit favoriteRequested(point,QString());});
        menu->popup(canvas_->mapToGlobal(position));
    }
    QPointF poiScreen(int i) const {
        return camera().screen(mapProject({pois_[i].poi.longitude,pois_[i].poi.latitude}));
    }
    // The pin under a canvas position (its head or its tip), or -1.
    int poiAt(QPointF position) const {
        int best=-1;double bestDistance=1e9;
        for(int i=0;i<pois_.size();++i){
            const auto tip=poiScreen(i);const double scale=i==selectedPoi_?1.3:1.;
            const double head=QLineF(tip-QPointF(0,kPoiPinHeadY*scale),position).length(),point=QLineF(tip,position).length();
            const double d=std::min(head<=12*scale?head:1e9,point<=8?point:1e9);
            if(d<bestDistance){bestDistance=d;best=i;}}
        return best;
    }
    void openSearch() {
        if(!map_) {workflowStatus_="请先从菜单选择已导入地图";updateNotice();return;}
        if(!flow_->startPoint()) {workflowStatus_="请先右键地图设置起点，再搜索兴趣点";noticeTimer_.start();updateNotice();return;}
        searchButton_->hide();searchBar_->show();searchInput_->setFocus();
    }
    void closeSearch() {
        if(poiSearch_) poiCancel_->store(true);
        searchBar_->hide();searchButton_->show();pois_.clear();selectedPoi_=-1;poiInfo_->hide();
        canvas_->setProperty("poiCount",0);schedule();
    }
    void searchPois() {
        const auto text=searchInput_->text().trimmed();const auto map=map_;
        if(text.isEmpty()) return;
        if(!flow_->startPoint()) {workflowStatus_="请先右键地图设置起点，再搜索兴趣点";updateNotice();return;}
        if(!map||!map->info().places) {workflowStatus_=map?map->info().limitation:QStringLiteral("请先从菜单选择已导入地图");updateNotice();return;}
        if(poiSearch_) poiCancel_->store(true);
        auto token=std::make_shared<std::atomic_bool>(false);poiCancel_=token;
        const auto origin=*flow_->startPoint();
        workflowStatus_=QString("正在搜索“%1”…").arg(text);updateNotice();
        auto* watcher=new QFutureWatcher<std::pair<QVector<data::PoiHit>,QString>>(this);poiSearch_=watcher;
        connect(watcher,&QFutureWatcher<std::pair<QVector<data::PoiHit>,QString>>::finished,this,[this,watcher,token,text,origin]{
            const auto [hits,error]=watcher->result();watcher->deleteLater();if(poiSearch_==watcher) poiSearch_=nullptr;
            if(token->load()) return;
            if(!error.isEmpty()) {workflowStatus_="兴趣点搜索失败："+error;updateNotice();return;}
            pois_=hits;selectedPoi_=-1;poiInfo_->hide();canvas_->setProperty("poiCount",int(hits.size()));
            workflowStatus_=hits.isEmpty()?QString("没有找到名称包含“%1”的兴趣点").arg(text)
                :hits.size()>=20?QString("“%1”：显示离起点最近的 20 个兴趣点").arg(text):QString("“%1”：找到 %2 个兴趣点").arg(text).arg(hits.size());
            noticeTimer_.start();updateNotice();
            if(!hits.isEmpty()) showAll(origin);
            schedule();emit poiResultsReady();
        });
        watcher->setFuture(QtConcurrent::run([map,text,origin,token]()->std::pair<QVector<data::PoiHit>,QString>{
            try{return {map->searchPlaces(text,origin,20,token),{}};}
            catch(const std::exception& e){return {{},QString::fromUtf8(e.what())};}}));
    }
    // Keeps the start and every result on screen when some are outside.
    void showAll(QPointF origin) {
        const auto actual=aspectView(view_,canvas_->size());const auto inner=actual.adjusted(actual.width()*.05,actual.height()*.05,-actual.width()*.05,-actual.height()*.05);
        QRectF box(mapProject(origin),QSizeF());bool outside=false;
        for(const auto& hit:pois_){const auto p=mapProject({hit.poi.longitude,hit.poi.latitude});box=box.united(QRectF(p,QSizeF()));if(!inner.contains(p))outside=true;}
        if(!outside) return;
        stopFollow();const double pad=std::max(80.,std::max(box.width(),box.height())*.15);view_=box.adjusted(-pad,-pad,pad,pad);clampView();regionTimer_.start();
    }
    void selectPoi(int i) {
        selectedPoi_=i;const auto& hit=pois_[i];
        const auto kind=hit.poi.kind.isEmpty()?hit.poi.category:hit.poi.category+" / "+hit.poi.kind;
        poiInfo_->setText(QString("<b>%1</b><br>类别：%2<br>距起点：%3<br>%4, %5<br><span style='color:gray'>右键该点可“到这去”</span>")
            .arg(hit.poi.name.toHtmlEscaped(),kind.toHtmlEscaped(),hit.distanceM>=1000?QString("%1 km").arg(hit.distanceM/1000,0,'f',2):QString("%1 m").arg(hit.distanceM,0,'f',0))
            .arg(hit.poi.latitude,0,'f',6).arg(hit.poi.longitude,0,'f',6));
        poiInfo_->adjustSize();placePoiInfo();poiInfo_->show();poiInfo_->raise();canvas_->setProperty("selectedPoi",i);schedule();
    }
    void placePoiInfo() {
        if(selectedPoi_<0||selectedPoi_>=pois_.size()) return;
        const auto p=poiScreen(selectedPoi_).toPoint();
        poiInfo_->move(std::clamp(p.x()-poiInfo_->width()/2,4,std::max(4,canvas_->width()-poiInfo_->width()-4)),
                       std::clamp(p.y()-poiInfo_->height()-int(kPoiPinHeadY*1.3+16),4,std::max(4,canvas_->height()-poiInfo_->height()-4)));
    }
    void showPoiMenu(int i) {
        auto* menu=new QMenu(canvas_);menu->setObjectName("poiMenu");menu->setAttribute(Qt::WA_DeleteOnClose);
        auto* go=menu->addAction("到这去");go->setObjectName("poiGoHere");
        const QPointF target(pois_[i].poi.longitude,pois_[i].poi.latitude);const auto name=pois_[i].poi.name;
        connect(go,&QAction::triggered,this,[this,target,name]{
            flow_->setEndpoint(false,target);workflowStatus_=QString("终点：%1").arg(name);
            if(flow_->startPoint()) plan();});
        auto* favorite=menu->addAction("收藏…");favorite->setObjectName("poiFavorite");
        connect(favorite,&QAction::triggered,this,[this,target,name]{emit favoriteRequested(target,name);});
        // Opens right next to the point.
        menu->popup(canvas_->mapToGlobal(poiScreen(i).toPoint()+QPoint(10,-6)));
    }
    void clampView() {
        if(!map_||!view_.isValid()) return;
        const auto actual=aspectView(view_,canvas_->size());
        const double aspect=double(std::max(1,canvas_->width()))/std::max(1,canvas_->height());
        const double maximum=40075016.68557849*std::min(1.,aspect);
        if(actual.width()>maximum) {const auto center=actual.center();view_=QRectF(center-QPointF(maximum/2,maximum/aspect/2),QSizeF(maximum,maximum/aspect));}
        const auto current=aspectView(view_,canvas_->size());const double half=40075016.68557849/2;
        const QPointF center(std::clamp(current.center().x(),-half+current.width()/2,half-current.width()/2),
                             std::clamp(current.center().y(),-half+current.height()/2,half-current.height()/2));
        view_.translate(center-current.center());
    }

    void zoom(double factor) {
        if(!map_) return;
        if(following_){follow_.zoom(factor);return;}
        const auto center=view_.center();
        const double width=std::clamp(view_.width()*factor,50.,100000.);const double height=width*view_.height()/view_.width();
        view_=QRectF(center-QPointF(width/2,height/2),QSizeF(width,height));clampView();schedule();regionTimer_.start();
    }
    void fit() {
        if(!map_) return;
        stopFollow();
        const auto bounds=map_->info().initialView;
        view_=QRectF(mapProject({bounds.minLon,bounds.minLat}),mapProject({bounds.maxLon,bounds.maxLat})).normalized();
        if(view_.width()<100) view_.adjust(-50,0,50,0);
        if(view_.height()<100) view_.adjust(0,-50,0,50);
        view_.adjust(-view_.width()*.05,-view_.height()*.05,view_.width()*.05,view_.height()*.05);
        clampView();schedule();regionTimer_.start();
    }
    void fitResults() {
        if(!map_) return;
        QVector<QPointF> points=flow_->state().route;points+=flow_->state().matched;points+=flow_->trackPoints();
        if(points.isEmpty()) return;
        stopFollow();const auto first=mapProject(points.front());double left=first.x(),right=left,top=first.y(),bottom=top;
        for(const auto& geo:points) {const auto p=mapProject(geo);left=std::min(left,p.x());right=std::max(right,p.x());top=std::min(top,p.y());bottom=std::max(bottom,p.y());}
        const double padding=std::max(80.,std::max(right-left,bottom-top)*.2);
        view_=QRectF(QPointF(left-padding,top-padding),QPointF(right+padding,bottom+padding));clampView();schedule();regionTimer_.start();
    }
    void loadVisible() {
        if(!map_) return;
        const auto view=camera();const bool names=!tilted_; // tilted: placed on the screen instead
        if(view.flat()) {pyramid_.request(view.view,view.size,theme_.isDark(),names);return;}
        // Tilted: everything on screen, at the resolution of the map centre.
        const auto area=view.footprint().boundingRect();const double extra=TilePyramid::kOverscan/view.pixelsPerMetre();
        covered_=area.adjusted(-extra,-extra,extra,extra);coveredScale_=view.pixelsPerMetre();loadedAt_=now();
        pyramid_.request(area,(area.size()*view.pixelsPerMetre()).toSize(),theme_.isDark(),names);
    }
    void refreshDatasets() {
        if(catalog_) return;
        auto* watcher=new QFutureWatcher<QVector<app::ImportResult>>(this);catalog_=watcher;
        connect(watcher,&QFutureWatcher<QVector<app::ImportResult>>::finished,this,[this,watcher] {
            const auto entries=watcher->result();catalog_=nullptr;watcher->deleteLater();datasets_->clear();
            if(entries.isEmpty()) {auto* empty=datasets_->addAction("暂无地图，请先导入");empty->setEnabled(false);}
            for(const auto& entry:entries) {
                auto* action=datasets_->addAction(entry.fileName);action->setToolTip(entry.sourceFormat);
                action->setCheckable(true);action->setChecked(flow_->activeDataset()&&flow_->activeDataset()->cachePath==entry.cachePath);
                connect(action,&QAction::triggered,this,[this,entry] {
                    // 依次尝试当前视图中心、武汉演示点；区域内没有道路时由工作流按道路实际分布取中心。
                    QVector<QPointF> candidates;
                    auto inside=[&entry](QPointF p){return entry.hasBounds&&p.x()>=entry.minLon&&p.x()<=entry.maxLon&&p.y()>=entry.minLat&&p.y()<=entry.maxLat;};
                    if(map_) {const auto center=geoPoint({.5,.5});if(inside(center))candidates.append(center);}
                    if(inside(QPointF(114.305,30.593))) candidates.append(QPointF(114.305,30.593));
                    flow_->loadNearRoads(entry,candidates,1.);
                });
            }
        });
        const auto directory=directory_;
        watcher->setFuture(QtConcurrent::run([directory] {
            QVector<app::ImportResult> all;const auto root=directory.isEmpty()?data::defaultImportCacheDirectory():directory;
            for(const auto& f:QDir(root).entryInfoList({"*.sqlite"},QDir::Files,QDir::Time)) {
                try {all.append(data::ImportedDataset(f.absoluteFilePath()).summary());}catch(const std::exception&) {}
            }
            all+=data::OsmxCache::list(directory.isEmpty()?data::OsmxCache::defaultDirectory():directory).entries;return all;
        }));
    }
    void schedule() {
        navigate_->setVisible(flow_->startPoint()&&flow_->endPoint()&&!(drive_&&drive_->active()));
        updateTilt();
        if(followTimer_.isActive()&&canvas_->isVisible()&&pose_){stale_=true;return;} // the next step draws it
        showView();if(!debounce_.isActive()) debounce_.start();
    }
    void showView() {
        ++revision_;placePoiInfo();updateDragHandle();const auto view=camera();
        canvas_->setViewport(view,mapColors(theme_.isDark()).land);
        if(!view.flat()&&!labelTimer_.isActive())labelTimer_.start(); // settle the names after the last movement
    }
    void render() {
        if(watcher_) {pending_=true;return;}if(canvas_->width()<2||canvas_->height()<2) return;
        const auto revision=revision_;auto state=flow_->state();const auto size=canvas_->size();
        // Continuous navigation keeps its recent fixes here: where the vehicle has been, not shown.
        if(state.liveTrail){state.observations.clear();state.matched.clear();}
        const auto camera=this->camera();const auto view=camera.view;
        // Test/diagnostic properties do not add visible performance panels.
        if(map_) {const auto center=mapUnproject(view.center());
            canvas_->setProperty("centerLongitude",center.x());canvas_->setProperty("centerLatitude",center.y());
            canvas_->setProperty("viewWidthMetres",view.width());canvas_->setProperty("viewHeightMetres",view.height());}
        auto content=std::make_shared<MapContent>();auto& c=*content;
        c.state=state;c.map=map_;c.dark=theme_.isDark();c.colors=mapColors(c.dark);c.start=flow_->startPoint();c.end=flow_->endPoint();
        c.navigation=drive_->snapshot();c.truth=drive_->truePosition();c.realGps=drive_->real();c.mine=mine_;
        c.startIsMine=myStart_&&c.start&&*c.start==*myStart_;canvas_->setProperty("startIsMyLocation",c.startIsMine);
        for(const auto& hit:pois_)c.pois.append({QPointF(hit.poi.longitude,hit.poi.latitude),hit.poi.name});
        c.selectedPoi=selectedPoi_;c.track=flow_->trackPoints();
        if(c.navigation&&c.navigation->currentPosition&&c.navigation->remainingDistanceM){
            const auto& at=c.navigation->currentPosition->coordinate;
            c.driven=splitRoute(state.route,{at.longitudeDeg,at.latitudeDeg},*c.navigation->remainingDistanceM);}
        if(followTimer_.isActive()&&pose_){c.vehicle=pose_;if(pose_->onRoute)c.driven=pose_->onRoute;}
        const auto& fixes=drive_->recentFixes();
        for(int i=0;i<fixes.size();++i){const auto& fix=fixes[i];
            c.gps.append({QPointF(fix.longitudeDeg,fix.latitudeDeg),fix.horizontalAccuracyM,
                fixes.size()>1?double(fixes.size()-1-i)/(fixes.size()-1):0.,i==fixes.size()-1});}
        const auto pyramidBase=pyramidBase_;const auto pyramidView=pyramidView_;const bool complete=pyramidComplete_;
        // Diagnostics shared by both drawing paths.
        auto published=[this,complete](int markers){
            canvas_->setProperty("realDataset",bool(map_));
            const auto& state=flow_->state();const int count=int(state.route.size()>1)+(state.liveTrail?0:int(state.observations.size()>1)+int(state.matched.size()>1));
            canvas_->setProperty("routeCount",count);canvas_->setProperty("markerCount",markers);
            canvas_->setProperty("regionRevision",pyramidRevision_);canvas_->setProperty("tilesComplete",complete);
        };
        if(canvas_->gpuActive()) {
            // Painted by the OpenGL layer whenever the view or the content changes.
            std::optional<QPointF> marker;const auto markers=buildScene(c,camera,marker).markers.size();
            canvas_->setProperty("mapPitch",camera.pitch);canvas_->setProperty("mapBearing",camera.bearing);
            if(!camera.flat()&&map_) {
                auto ground=std::make_shared<renderer::GroundScene>();ground->image=pyramidBase;ground->view=pyramidView;ground->land=c.colors.land;
                // Same hue as the flat footprints; walls darker, roofs lighter.
                const auto base=c.colors.building;ground->wallDark=base.darker(c.dark?150:145);ground->wallLight=c.dark?base.lighter(130):base.darker(105);
                ground->roof=base.lighter(c.dark?150:104);
                ground->metresPerUnit=std::cos(mapUnproject(view.center()).y()*std::acos(-1.)/180.);
                if(c.vehicle)ground->clearAround=c.vehicle->world;
                ground->tiles=buildings_.tiles(camera);canvas_->setProperty("buildingsComplete",buildings_.complete());
                canvas_->setGround(std::move(ground));
            }
            canvas_->setScene([this,content,pyramidBase,pyramidView](QPainter& p,const MapCamera& camera){paintMap(p,*content,pyramidBase,pyramidView,camera,labels_,now());});
            published(int(markers));emit framePublished();return;
        }
        const auto image=cache_;const auto key=key_;const auto tile=tile_;const auto tileKey=tileKey_;const auto roadsRevision=pyramidRevision_;
        auto* watcher=new QFutureWatcher<Prepared>(this);watcher_=watcher;
        connect(watcher,&QFutureWatcher<Prepared>::finished,this,[this,watcher,revision,view,published] {
            const auto result=watcher->result();watcher_=nullptr;watcher->deleteLater();
            if(revision==revision_&&!canvas_->gpuActive()) {
                if(result.render.error.isEmpty()) {
                    canvas_->setFrame(result.render.frame,view);cache_=result.render.baseCache;key_=result.render.baseCacheKey;tile_=result.tile;tileKey_=result.tileKey;
                    published(result.render.stats.markerCount);
                    canvas_->setProperty("cacheHit",result.render.stats.cacheHit);canvas_->setProperty("renderElapsedMs",result.totalMs);
                    canvas_->setProperty("renderFrameBytes",qulonglong(result.render.stats.frameBytes));
                    canvas_->setProperty("renderBaseCacheBytes",qulonglong(result.render.stats.baseCacheBytes));
                    emit framePublished();
                } else canvas_->setNotice(result.render.error);
            }
            if(pending_||revision!=revision_) {pending_=false;debounce_.start();}
        });
        watcher->setFuture(QtConcurrent::run([content,roadsRevision,view,size,image,key,tile,tileKey,pyramidBase,pyramidView] {
            return draw(*content,roadsRevision,view,size,image,key,tile,tileKey,pyramidBase,pyramidView);
        }));
    }
    // GPU switch in the map menu. Without a GPU it stays off and disabled; with
    // one it starts on unless the saved preference says otherwise.
    void setupGpu() {
        const auto& gpu=renderer::gpuInfo();
        gpuAction_->setText(gpu.available?QStringLiteral("GPU 渲染"):QStringLiteral("GPU 渲染（%1）").arg(gpu.reason));
        gpuAction_->setEnabled(gpu.available);gpuAction_->setToolTip(gpu.renderer);
        canvas_->setProperty("gpuAvailable",gpu.available);canvas_->setProperty("gpuRenderer",gpu.renderer);
        // Also created when the switch is saved as off, see MapGlLayer.
        if(gpu.available) canvas_->createGpuLayer();
        applyGpu(gpu.available);
    }
    void applyGpu(bool on) {
        on=on&&renderer::gpuInfo().available;
        if(!on) setCity(false,true);
        gpuAction_->setChecked(on);canvas_->setGpuActive(on);canvas_->setProperty("gpuActive",on);applyCapabilities();
        // The CPU path starts again from the current base map.
        cache_=tile_=QImage();key_.clear();tileKey_.clear();schedule();
    }
    Theme& theme_;app::NavigationWorkflow* flow_;QString directory_;
    MapCanvas* canvas_;QPushButton* plan_;QPushButton* navigate_=nullptr;bool navigateAfterPlan_=false,replanWhenReady_=false;QMenu *menu_,*datasets_;QAction *gpuAction_=nullptr,*onlyMap_,*cancel_,*exportTrack_=nullptr,*matchTrack_=nullptr,*clearTrack_=nullptr;
    static constexpr double kMinTilt=20,kStartTilt=50; // degrees; the flat map is the untilted view
    static constexpr double kLevelSlack=.1;            // keeps the view from changing back and forth at the limit
    bool city_=false,tilted_=false;                    // chosen layer; whether it is shown tilted at this scale
    double pitch_=0,bearing_=0,cityPitch_=kStartTilt,cityBearing_=0; // of the view; to return to when close again
    QTimer tiltTimer_;double tiltFrom_=0,turnFrom_=0,tiltStart_=0;
    QMenu *layerMenu_=nullptr,*algorithmMenu_=nullptr;QAction *flatLayer_=nullptr,*cityLayer_=nullptr;QPushButton* layerButton_=nullptr;
    BuildingStore buildings_;QString buildingStatus_;
    // 3D navigation.
    VehicleTrack vehicle_;FollowCamera follow_;std::optional<VehiclePose> pose_;std::optional<QPointF> vehicleAt_;QElapsedTimer clock_;
    QTimer followTimer_,labelTimer_;bool following_=false,stale_=false,autoTilt_=true,closeUp_=true;double followPitch_=kStartTilt,followTilt_=kStartTilt,steppedAt_=0,coveredScale_=1,loadedAt_=-1e9;QRectF covered_;
    QPushButton* recenter_=nullptr;SceneLabels labels_;
    TilePyramid pyramid_;QImage pyramidBase_;QRectF pyramidView_;quint64 pyramidRevision_=0;bool pyramidComplete_=false;
    std::shared_ptr<const app::MapDataSource> map_; // the open map; empty before one is chosen
    QRectF view_;QTimer debounce_,regionTimer_,noticeTimer_;
    quint64 revision_=0;bool pending_=false;
    QFutureWatcher<Prepared>* watcher_=nullptr;QFutureWatcher<QVector<app::ImportResult>>* catalog_=nullptr;
    QImage cache_,tile_;QString key_,tileKey_,regionStatus_,workflowStatus_,lastStatus_;
    QPushButton* voiceButton_=nullptr;bool voiceListening_=false;bool locateAsStart_=false;
    QPushButton* searchButton_=nullptr;QFrame* searchBar_=nullptr;QLineEdit* searchInput_=nullptr;QLabel* poiInfo_=nullptr;
    QVector<data::PoiHit> pois_;int selectedPoi_=-1;
    QFutureWatcher<std::pair<QVector<data::PoiHit>,QString>>* poiSearch_=nullptr;std::shared_ptr<std::atomic_bool> poiCancel_=std::make_shared<std::atomic_bool>(false);
    SimulatedDrive* drive_=nullptr;
    QFrame* navPanel_=nullptr;QLabel* navSource_=nullptr;QLabel* navState_=nullptr;
    QPushButton* navStart_=nullptr;QPushButton* navPause_=nullptr;QPushButton* navStop_=nullptr;QComboBox* navSpeed_=nullptr;QPushButton* navVoice_=nullptr;
    QComboBox* navLocation_=nullptr;contracts::LocationSource* realLocation_=nullptr;
    QFrame* confirm_=nullptr;QLabel* confirmText_=nullptr;
    QPushButton* locate_=nullptr;app::CurrentLocation* locator_=nullptr;std::optional<UserFix> mine_;
    std::optional<QPointF> myStart_;  // start point set by 定位到我的位置 (drawn as the blue position icon)
};
}
QWidget* createMapPage(Theme& theme,QWidget* parent) {
    auto* flow=new app::NavigationWorkflow(parent);auto* page=new MapPage(theme,flow,{},parent);
    if(!parent) flow->setParent(page);
    return page;
}
QWidget* createMapPage(Theme& theme,app::NavigationWorkflow* flow,const QString& cache,QWidget* parent) {
    return new MapPage(theme,flow,cache,parent);
}
}
#include "MapView.moc"
