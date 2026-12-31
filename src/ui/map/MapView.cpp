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
#include <QLineEdit>
#include <QListWidget>
#include <QScopedValueRollback>
#include <QSignalBlocker>
#include "data/osmx/OsmxCache.h"
#include "pal/linux/renderer/LinuxRenderer.h"
#include "pal/linux/renderer/GpuSupport.h"
#include "pal/linux/renderer/OffscreenGround.h"
#include "pal/linux/renderer/MapCamera.h"
#include "MapFrame.h"
#include "MapOverlays.h"
#include "MapPainting.h"
#include "MapGlLayer.h"
#include "BuildingStore.h"
#include "FollowCamera.h"
#include "SceneLabels.h"
#include "RouteSplit.h"
#include "app/RoutePlanning.h"
#include "app/guidance/RouteGuidance.h"
#include "algorithms/roadmodel/RoadModel.h"
#include "ui/common/Components.h"
#include "ui/common/Icons.h"
#include "ui/common/Theme.h"
#include <QtConcurrent>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileDialog>
#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QMenu>
#include <QActionGroup>
#include <QComboBox>
#include <array>
#include <tuple>
#include <functional>
#include <QMouseEvent>
#include <QPainter>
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
    // Live drawing: the scene is painted for the current view whenever that changes,
    // instead of a frame prepared by the CPU worker. With a GPU into the OpenGL layer;
    // without one onto the widget itself, with the 3D ground from OffscreenGround.
    using ScenePainter=std::function<void(QPainter&,const MapCamera&)>;
    // Tilted view: ground and buildings, drawn with OpenGL below the scene.
    void setGround(std::shared_ptr<const renderer::GroundScene> ground) {ground_=std::move(ground);refresh();}
    void createGpuLayer() {if(!gl_)gl_=new MapGlLayer(this,[this](renderer::BuildingLayer& layer,QSize framebuffer){
        if(camera_.flat()||!ground_||!view_.isValid())return;
        QElapsedTimer timer;timer.start();
        if(!layer.draw(camera_,*ground_,framebuffer)){QMetaObject::invokeMethod(this,[this,error=layer.error()]{emit groundFailed(error);},Qt::QueuedConnection);return;}
        showStats(layer.stats(),timer);
    },[this](QPainter& p){paintScene(p);});}
    bool live() const {return live_;}
    void setLive(bool on) {
        if(on==live_) return;
        if(on){live_=true;if(gl_){gl_->setGeometry(rect());gl_->lower();gl_->show();}} // below the navigation bar and POI card
        else {
            // Keep the last picture until the CPU worker delivers its first frame.
            if(scene_&&gl_&&gl_->isValid()){frame_=gl_->grabFramebuffer();frame_.setDevicePixelRatio(1);frameView_=view_;}
            else if(scene_&&!gl_&&view_.isValid()) {
                const double ratio=devicePixelRatioF();QImage last((QSizeF(size())*ratio).toSize(),QImage::Format_RGB32);last.setDevicePixelRatio(ratio);
                {QPainter p(&last);paintLive(p);}
                last.setDevicePixelRatio(1);frame_=last;frameView_=view_;
            }
            if(gl_)gl_->hide();
            live_=false;scene_=nullptr;emulated_.reset();groundImage_=QImage();drawnGround_.reset();
        }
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
    void dropped(); // the map was dragged and let go
    void menuRequested(QPoint position);
    void markerDragStarted();
    void markerDragged(QPointF fraction);
    void markerDragFinished();
protected:
    void paintEvent(QPaintEvent*) override {
        if(live_&&gl_) return; // covered by the OpenGL layer
        QPainter p(this);
        if(live_){paintLive(p);return;}
        p.fillRect(rect(),background_);
        if(!frame_.isNull()) p.drawImage(mapFrameTargetRect(frameView_,view_,size()),frame_);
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
        const bool click=drag_&&!moved_,drop=drag_&&moved_;drag_=false;setCursor(Qt::OpenHandCursor);
        if(click) emit clicked({e->position().x()/width(),e->position().y()/height()});
        if(drop) emit dropped();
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
    void refresh() {if(live_&&gl_)gl_->update();else update();}
    void paintScene(QPainter& p) {
        QElapsedTimer timer;timer.start();
        // Just turned on: the last CPU picture until the first scene arrives.
        if(scene_&&view_.isValid())scene_(p,camera_);else{p.fillRect(rect(),background_);if(!frame_.isNull())p.drawImage(mapFrameTargetRect(frameView_,view_,size()),frame_);}
        setProperty("gpuPaintMs",timer.nsecsElapsed()/1e6);setProperty("gpuFrames",property("gpuFrames").toULongLong()+1);
    }
    void showStats(const renderer::BuildingFrameStats& stats,const QElapsedTimer& timer) {
        setProperty("groundPaintMs",timer.nsecsElapsed()/1e6);
        setProperty("buildingTiles",stats.tiles);setProperty("buildingCount",stats.buildings);setProperty("buildingTriangles",stats.triangles);
        setProperty("buildingGpuBytes",stats.gpuBytes);
    }
    // Without a GPU: the ground from emulated OpenGL, everything else by the raster painter.
    void paintLive(QPainter& p) {
        p.setRenderHints(QPainter::Antialiasing|QPainter::TextAntialiasing|QPainter::SmoothPixmapTransform);
        if(scene_&&!camera_.flat()&&ground_&&view_.isValid()) {
            // Repainting for a button above the map does not draw the ground again.
            const QSize pixels=(QSizeF(size())*devicePixelRatioF()).toSize();
            const auto same=[](const MapCamera& a,const MapCamera& b){return a.view==b.view&&a.size==b.size&&a.pitch==b.pitch&&a.bearing==b.bearing;};
            if(groundImage_.isNull()||drawnGround_!=ground_||drawnPixels_!=pixels||!same(drawnCamera_,camera_)) {
                QElapsedTimer timer;timer.start();
                if(!emulated_)emulated_=std::make_unique<renderer::OffscreenGround>();
                groundImage_=emulated_->draw(camera_,*ground_,pixels);drawnGround_=ground_;drawnPixels_=pixels;drawnCamera_=camera_;
                if(groundImage_.isNull()) {
                    p.fillRect(rect(),background_);
                    QMetaObject::invokeMethod(this,[this,error=emulated_->error()]{emit groundFailed(error);},Qt::QueuedConnection);return;
                }
                showStats(emulated_->stats(),timer);
            }
            p.drawImage(QRectF(rect()),groundImage_);
        }
        paintScene(p);
    }
    bool overHandle(QPointF position) const {
        for(const auto& handle:handles_)if(QLineF(handle,position).length()<=kHandleRadius)return true;
        return false;}
    QImage frame_;QRectF frameView_,view_;QColor background_{"#F2F3F4"};
    QPointF pressed_,last_;bool drag_=false,moved_=false,markerDrag_=false,orbit_=false;
    QVector<QPointF> handles_;
    MapGlLayer* gl_=nullptr;ScenePainter scene_;bool live_=false; // gl_: only with a GPU
    std::unique_ptr<renderer::OffscreenGround> emulated_;QImage groundImage_;std::shared_ptr<const renderer::GroundScene> drawnGround_;MapCamera drawnCamera_;QSize drawnPixels_;
    MapCamera camera_;std::shared_ptr<const renderer::GroundScene> ground_;
};
class MapPage final : public QWidget {
    Q_OBJECT
public:
    MapPage(Theme& theme,app::NavigationWorkflow* flow,QString directory,QWidget* parent)
        :QWidget(parent),theme_(theme),flow_(flow),directory_(std::move(directory)),pyramid_(this,directory_.isEmpty()?QString():QDir(directory_).filePath("map-pyramids")) {
        setObjectName("mapPage");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
        canvas_=new MapCanvas;layout->addWidget(canvas_,1);setFocusProxy(canvas_);
        trip_=new TripBar;layout->addWidget(trip_);trip_->hide();
        createOverlays();
        locator_=new app::CurrentLocation(this);locator_->setObjectName("currentLocation");
        connect(locator_,&app::CurrentLocation::progress,this,[this](const QString& text){workflowStatus_=text;noticeTimer_.stop();updateNotice();});
        connect(locator_,&app::CurrentLocation::located,this,&MapPage::showMyLocation);
        connect(locator_,&app::CurrentLocation::failed,this,[this](const QString& reason){
            const bool planning=std::exchange(planAfterLocate_,false);
            if(std::exchange(locateAsStart_,false)) emit myLocationFailed(reason);
            locate_->setEnabled(true);canvas_->setProperty("myLocationError",reason);
            workflowStatus_=planning?reason+QStringLiteral("。也可以右键地图，选“设为起点”"):reason;noticeTimer_.stop();updateNotice();refreshPanels();});
        // Truth -> simulated GPS -> FMM matching -> displayed vehicle (SimulatedDrive).
        drive_=new SimulatedDrive(flow_,this);drive_->setObjectName("simulatedDrive");
        connect(trip_->sound,&QPushButton::toggled,this,[this](bool on){drive_->setVoiceEnabled(on);trip_->sound->setIconName(on?"sound":"mute");
            trip_->sound->setToolTip(on?QStringLiteral("语音播报：开"):QStringLiteral("语音播报：关"));});
        connect(drive_,&SimulatedDrive::announcement,this,[this](const QString& text){canvas_->setProperty("lastAnnouncement",text);spoken_=text;spokenTimer_.start();refreshToast();});
        connect(drive_,&SimulatedDrive::failed,this,[this](const QString& reason){workflowStatus_=reason;noticeTimer_.stop();updateNotice();});
        connect(drive_,&SimulatedDrive::notice,this,&MapPage::showVoiceStatus);
        connect(drive_,&SimulatedDrive::changed,this,[this]{updateNavigationControls();updateVehicle();schedule();});
        connect(routes_->start,&QPushButton::clicked,this,&MapPage::startNavigation);
        connect(trip_->pause,&QPushButton::clicked,this,[this]{drive_->setPaused(!drive_->paused());});
        connect(trip_->stop,&QPushButton::clicked,this,&MapPage::stopNavigation);
        connect(trip_->overview,&QPushButton::clicked,this,[this]{if(following_||!city_||!fitted_)fitResults();else startFollow();});
        connect(trip_->speed,&QPushButton::clicked,this,[this]{setSpeed(multiplier_>=4?1:multiplier_*2);});
        connect(canvas_,&MapCanvas::markerDragStarted,this,[this]{canvas_->setProperty("markerDragging",true);drive_->beginDrag();});
        connect(canvas_,&MapCanvas::markerDragged,this,[this](QPointF fraction){drive_->dragTo(geoPoint(fraction));});
        connect(canvas_,&MapCanvas::markerDragFinished,this,[this]{canvas_->setProperty("markerDragging",false);drive_->endDrag();});
        connect(routes_->source,&QComboBox::currentIndexChanged,this,[this](int){updateNavigationControls();});
        // The layers button opens this menu; everything that is not needed while driving sits below 更多操作.
        layerMenu_=new QMenu(this);layerMenu_->setObjectName("mapLayerMenu");layerMenu_->setToolTipsVisible(true);
        menu_=new QMenu(QStringLiteral("更多操作"),this);menu_->setObjectName("mapMainMenu");
        datasets_=new QMenu(QStringLiteral("切换地图"),this);datasets_->setObjectName("mapDatasetsMenu");
        menu_->addMenu(datasets_);showDatasets({});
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
        for(const auto mode:app::kRouteModes){
            auto* action=routeMode->addAction(app::routeModeName(mode));action->setObjectName(routeModeActionName(mode));action->setCheckable(true);
            action->setChecked(mode==flow_->routeMode());routeGroup->addAction(action);
            connect(action,&QAction::triggered,this,[this,mode]{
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
        auto* clarity=new QMenu("地图清晰度",this);clarity->setObjectName("mapClarityMenu");
        auto* clarityGroup=new QActionGroup(clarity);clarityGroup->setExclusive(true);
        for(const auto& [label,name,level]:{std::tuple{"高",  "mapClarityHigh",MapClarity::High},std::tuple{"中","mapClarityMedium",MapClarity::Medium},std::tuple{"低","mapClarityLow",MapClarity::Low}}){
            auto* action=clarity->addAction(QString::fromUtf8(label));action->setObjectName(name);action->setCheckable(true);
            action->setChecked(level==pyramid_.clarity());clarityGroup->addAction(action);
            connect(action,&QAction::triggered,this,[this,level=level]{pyramid_.setClarity(level);if(map_)loadVisible();});
        }
        gpuAction_=new QAction("GPU 渲染",this);gpuAction_->setObjectName("mapGpuRendering");gpuAction_->setCheckable(true);
        connect(gpuAction_,&QAction::triggered,this,[this](bool on){applyGpu(on);emit gpuRenderingChanged(on);});
        auto* layers=new QActionGroup(layerMenu_);layers->setExclusive(true);
        flatLayer_=layerMenu_->addAction("平面图层");flatLayer_->setObjectName("mapFlatLayer");
        cityLayer_=layerMenu_->addAction("3D 城市图层");cityLayer_->setObjectName("map3dLayer");
        cityLayer_->setToolTip("放大到街区后显示 3D 建筑，缩小时显示平面地图。按住 Ctrl 拖动（或 Shift+方向键）可旋转和倾斜");
        for(auto* layer:{flatLayer_,cityLayer_}){layer->setCheckable(true);layers->addAction(layer);connect(layer,&QAction::triggered,this,[this,layer]{chooseCity(layer==cityLayer_);});}
        flatLayer_->setChecked(true);
        gpsAction_=new QAction("显示 GPS 点与图例",this);gpsAction_->setObjectName("mapShowGps");gpsAction_->setCheckable(true);
        gpsAction_->setToolTip("导航时显示定位点、精度圈和模拟的真实位置，用于检查地图匹配");connect(gpsAction_,&QAction::toggled,this,[this]{schedule();});
        layerMenu_->addSeparator();layerMenu_->addAction(gpsAction_);layerMenu_->addMenu(clarity);layerMenu_->addAction(gpuAction_);
        layerMenu_->addSeparator();layerMenu_->addMenu(menu_);
        connect(layerButton_,&QPushButton::clicked,this,[this]{
            layerMenu_->popup(layerButton_->mapToGlobal(QPoint(-layerMenu_->sizeHint().width()-8,0)));});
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
        auto* themeMenu=menu_->addMenu("界面主题");themeMenu->setObjectName("mapThemeMenu");
        auto* themeGroup=new QActionGroup(this);
        for(const auto& info:themes()) {
            auto* action=themeMenu->addAction(info.name);action->setObjectName("mapTheme_"+info.id);action->setData(info.id);action->setCheckable(true);themeGroup->addAction(action);
            connect(action,&QAction::triggered,this,[this,id=info.id]{theme_.select(id);});
        }
        connect(themeMenu,&QMenu::aboutToShow,this,[this,themeGroup]{for(auto* a:themeGroup->actions())a->setChecked(a->data().toString()==theme_.current().id);});
        connect(menu_,&QMenu::aboutToShow,this,[this]{onlyMap_->setChecked(window()->property("mapOnly").toBool());refreshDatasets();updateTrackActions();});
        connect(place_->plan,&QPushButton::clicked,this,&MapPage::planFromCard);
        auto* planShortcut=new QShortcut(QKeySequence("Ctrl+Return"),this);planShortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(planShortcut,&QShortcut::activated,this,&MapPage::plan);
        auto* escape=new QShortcut(QKeySequence(Qt::Key_Escape),this);escape->setContext(Qt::WidgetWithChildrenShortcut);
        connect(escape,&QShortcut::activated,this,[this]{
            if(resultsOpen_) closeResults();else if(adjusting_) setAdjusting(false);else if(stage()==Stage::Route) leaveRoute();else if(stage()==Stage::Place) clearDestination();});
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
            canvas_->setFocus();flow_->acceptMapPoint(geoPoint(f));});
        connect(canvas_,&MapCanvas::dropped,this,[this]{if(adjusting_)movePlaceToCrosshair();});
        connect(canvas_,&MapCanvas::menuRequested,this,[this](QPoint position){
            const int hit=poiAt(position);
            if(hit>=0) showPoiMenu(hit); else showPointMenu(position);});
        connect(canvas_,&MapCanvas::resized,this,[this]{
            // An untouched route overview follows the window size; a view the user chose stays.
            const bool overview=stage()==Stage::Route&&!following_&&(flyTimer_.isActive()||(fitTarget_.isValid()&&view_==fitTarget_));
            clampView();placeOverlays();if(overview) fitResults();schedule();regionTimer_.start();});
        connect(flow_,&app::NavigationWorkflow::changed,this,&MapPage::sync);
        connect(&pyramid_,&TilePyramid::statusChanged,this,[this](const QString& text){
            if(following_&&text==TilePyramid::preparingText()) return; // reloads all the time while driving
            regionStatus_=text;updateNotice();});
        connect(flow_,&app::NavigationWorkflow::completed,this,[this](const QString& kind,bool ok){
            // The screen itself shows these results.
            if(ok&&(kind==QStringLiteral("加载路网")||kind==QStringLiteral("路线规划"))) {quietStatus_=flow_->status();updateNotice();}});
        connect(&pyramid_,&TilePyramid::labelsReady,this,[this](QVector<SceneLabel> labels){canvas_->setProperty("sceneLabelCount",int(labels.size()));labels_.setLabels(std::move(labels));schedule();});
        connect(&pyramid_,&TilePyramid::frameReady,this,[this](QImage image,QRectF view,PyramidStats stats){
            pyramidBase_=image;pyramidView_=view;++pyramidRevision_;pyramidComplete_=stats.complete;
            regionStatus_=stats.roads?QString():QString("当前范围没有已导入道路");updateNotice();
            canvas_->setProperty("tileZoom",stats.zoom);canvas_->setProperty("tileCount",stats.tiles);
            canvas_->setProperty("roadCount",stats.roads);
            canvas_->setProperty("tileCacheHits",stats.hits);canvas_->setProperty("parentTiles",stats.parents);
            schedule();
        });
        connect(&theme_,&Theme::changed,this,[this]{
            // 底图只分浅色和深色：同类主题之间切换时留着已画好的底图，不闪烁。
            if(baseDark_!=theme_.isDark()) {baseDark_=theme_.isDark();pyramidBase_={};}
            if(stage()==Stage::Route) refreshRoutes();
            schedule();regionTimer_.start();});
        debounce_.setSingleShot(true);debounce_.setInterval(30);connect(&debounce_,&QTimer::timeout,this,&MapPage::render);
        regionTimer_.setSingleShot(true);regionTimer_.setInterval(180);connect(&regionTimer_,&QTimer::timeout,this,&MapPage::loadVisible);
        clock_.start();followTimer_.setInterval(33);followTimer_.setTimerType(Qt::PreciseTimer);connect(&followTimer_,&QTimer::timeout,this,&MapPage::followStep);
        tiltTimer_.setInterval(16);tiltTimer_.setTimerType(Qt::PreciseTimer);connect(&tiltTimer_,&QTimer::timeout,this,&MapPage::tiltStep);
        labelTimer_.setSingleShot(true);labelTimer_.setInterval(int(SceneLabels::kReplaceSeconds*1000)+20);
        connect(&labelTimer_,&QTimer::timeout,this,[this]{if(!camera().flat())canvas_->setViewport(camera(),mapColors(theme_.isDark()).land);});
        noticeTimer_.setSingleShot(true);noticeTimer_.setInterval(6000);connect(&noticeTimer_,&QTimer::timeout,this,[this]{workflowStatus_.clear();updateNotice();});
        spokenTimer_.setSingleShot(true);spokenTimer_.setInterval(6000);connect(&spokenTimer_,&QTimer::timeout,this,[this]{spoken_.clear();refreshToast();});
        // Loading the next tiles takes a moment on every movement; only a longer wait is worth a message.
        toastDelay_.setSingleShot(true);toastDelay_.setInterval(700);connect(&toastDelay_,&QTimer::timeout,this,[this]{slowLoading_=true;refreshToast();});
        flyTimer_.setInterval(16);flyTimer_.setTimerType(Qt::PreciseTimer);connect(&flyTimer_,&QTimer::timeout,this,&MapPage::flyStep);
        searchDelay_.setSingleShot(true);searchDelay_.setInterval(320);connect(&searchDelay_,&QTimer::timeout,this,[this]{searchPois(false);});
        setupGpu();
        {const QScopedValueRollback quiet(quiet_,true);sync();}refreshDatasets();schedule();
    }
    ~MapPage() override {
        delete drive_;drive_=nullptr;
        if(watcher_) watcher_->waitForFinished();
        if(catalog_) catalog_->waitForFinished();
        if(poiSearch_) {poiCancel_->store(true);poiSearch_->waitForFinished();}
        if(compare_) {compareCancel_->store(true);compare_->waitForFinished();}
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
        search_->setVoiceShown(true);trip_->mic->show();
        for(auto* b:{search_->voice,trip_->mic}) {b->setEnabled(available);b->setToolTip(available?voiceIdleTip():QStringLiteral("语音控制不可用：")+reason);}
    }
    // 聆听中按钮改为品牌色实底，再点一下结束聆听。
    void setVoiceListening(bool listening) {
        if(voiceListening_==listening) return;
        voiceListening_=listening;
        for(auto* b:{search_->voice,trip_->mic}) {
            b->setAccessibleName(listening?QStringLiteral("结束语音输入"):QStringLiteral("语音控制"));
            b->setToolTip(listening?QStringLiteral("正在聆听，说完后再点一下结束"):voiceIdleTip());b->setFilled(listening);}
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
    void askConfirmation(const QString& question) {confirm_->ask(question);confirm_->show();placeOverlays();}
    void closeConfirmation() {confirm_->hide();}
    // 定位到我的位置；asStart=true 时把结果设为起点（导航中不改），结果经 myLocationFound/myLocationFailed 通知。
    bool locateMeNow(bool asStart) {if(!map_) return false;locateAsStart_=asStart;locateMe();return true;}
    // 只规划不导航（起终点都有、未在计算时）。
    bool planNow() {if(!map_||flow_->busy()||!flow_->startPoint()||!flow_->endPoint()) return false;plan();return true;}
    bool showRoute() {if(!routeReady()) return false;fitResults();return true;}
    // 与菜单“路线模式”相同：更新选中项、工作流模式，并按新模式重新规划已有起终点。
    // 已经是某种行车路线时，“行车模式”不改变它。
    void applyRouteMode(bool driving) {
        const auto mode=!driving?app::RouteMode::General:app::isDriving(flow_->routeMode())?flow_->routeMode():app::RouteMode::Driving;
        if(auto* action=routeModeAction(mode)) action->trigger();
    }
    // 语音状态/识别结果显示在地图提示区，6 秒后消退。
    void showVoiceStatus(const QString& text) {voiceStatus_=workflowStatus_=text;noticeTimer_.stop();updateNotice();noticeTimer_.start();}
    // 应用层给端点起的名称（收藏、历史、语音地点）。
    void setEndpointName(bool start,QPointF geo,const QString& name) {
        (start?departure_:destination_)=NamedPlace{geo,name.isEmpty()?pickedName():name,start?QString():describe(geo)};refreshPanels();
    }
    // 收藏的位置（QPointF），目的地卡片的星标据此显示。
    void setFavorites(const QVariantList& places) {favorites_.clear();for(const auto& p:places)favorites_.append(p.toPointF());refreshPanels();}
    // 只显示地图：隐藏所有浮层和行程条。
    void setBare(bool on) {if(bare_==on) return;bare_=on;refreshPanels();}
    // 正在恢复上次的地图时不显示“还没有打开地图”。
    void setRestoring(bool on) {restoring_=on;refreshPanels();}
    void popupDatasets(QPoint at) {refreshDatasets();datasets_->popup(at-QPoint(0,datasets_->sizeHint().height()));}
    void focusSearch() {if(!search_->isHidden()) {search_->input->setFocus();search_->input->selectAll();}}
    // 已保存的 GPU 渲染偏好；没有 GPU 时保持关闭，不改写偏好。
    void setGpuRendering(bool on) {applyGpu(on);}
signals:
    void confirmationAnswered(bool yes);
    // 导航开始或结束：导航时由行程条代替底部导航栏。
    void navigatingChanged(bool navigating);
    // 用户在搜索结果或地图上选定了有名称的端点，供历史记录使用。
    void endpointNamed(bool start,QPointF geo,const QString& name);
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
    enum class Stage {Empty,Browse,Place,Route,Drive};
    // 路线比较：同一对起终点在各种模式下的路线，与 RoutePanel::cards 顺序相同。
    static constexpr int kChoices=RoutePanel::kCards;
    static constexpr std::array<app::RouteMode,kChoices> kCardModes{app::RouteMode::Fastest,app::RouteMode::FewerSignals,app::RouteMode::Driving,app::RouteMode::General};
    struct Choice {app::WorkflowResult result;app::guidance::RouteGuidance guidance;bool ready=false;QString problem;};
    using Choices=std::array<Choice,kChoices>;
    struct NamedPlace {QPointF geo;QString name,address;bool picked() const {return name==pickedName();}};
    static int choiceOf(app::RouteMode mode) {return int(std::find(kCardModes.begin(),kCardModes.end(),mode)-kCardModes.begin());}
    static QString routeModeActionName(app::RouteMode mode) {auto key=app::routeModeKey(mode);key[0]=key[0].toUpper();return QStringLiteral("routeMode")+key;}
    QAction* routeModeAction(app::RouteMode mode) const {return findChild<QAction*>(routeModeActionName(mode));}
    static QString voiceIdleTip() {return QStringLiteral("语音控制：点一下后说出指令，如“开始导航”“导航到公司”“重新规划”“放大”“还有多远”");}
    void createOverlays() {
        brand_=new BrandChip(canvas_);search_=new SearchBox(canvas_);results_=new ResultsPanel(canvas_);place_=new PlaceCard(canvas_);routes_=new RoutePanel(canvas_);
        guide_=new GuidanceCard(canvas_);speed_=new SpeedCard(canvas_);lanes_=new LanePanel(canvas_);road_=new RoadChip(canvas_);
        compass_=new CompassButton(canvas_);layersPanel_=new ToolPanel(canvas_);zoomPanel_=new ToolPanel(canvas_);locatePanel_=new ToolPanel(canvas_);
        layerButton_=layersPanel_->add("layers",QStringLiteral("图层与更多操作"));layerButton_->setObjectName("mapLayerButton");
        auto* in=zoomPanel_->add("plus",QStringLiteral("放大"));in->setObjectName("mapZoomIn");connect(in,&QPushButton::clicked,this,&MapPage::zoomIn);
        auto* out=zoomPanel_->add("minus",QStringLiteral("缩小"));out->setObjectName("mapZoomOut");connect(out,&QPushButton::clicked,this,&MapPage::zoomOut);
        // GeoClue2 first, IP lookup when the system has no location.
        locate_=locatePanel_->add("locate",QStringLiteral("定位到我的位置"));locate_->setObjectName("locateMeButton");locate_->setAccented(true);
        locate_->setToolTip("定位到我的位置（系统定位不可用时用 IP 定位，城市级）");connect(locate_,&QPushButton::clicked,this,&MapPage::locateMe);
        // Shown in 3D navigation after the map was moved away from the vehicle.
        recenter_=new ActionButton(QStringLiteral("回到车辆"),canvas_);recenter_->setObjectName("recenterVehicle");recenter_->setIconName("navigate");
        recenter_->setToolTip("回到车辆位置并继续跟随");connect(recenter_,&QPushButton::clicked,this,&MapPage::startFollow);
        toast_=new Toast(canvas_);confirm_=new ConfirmBar(canvas_);empty_=new EmptyMapCard(canvas_);
        for(QWidget* w:std::initializer_list<QWidget*>{results_,place_,routes_,guide_,speed_,lanes_,road_,recenter_,toast_,confirm_,empty_}) w->hide();
        connect(confirm_->no,&QPushButton::clicked,this,[this]{emit confirmationAnswered(false);});
        connect(confirm_->yes,&QPushButton::clicked,this,[this]{emit confirmationAnswered(true);});
        connect(compass_,&QPushButton::clicked,this,&MapPage::northUp);
        connect(search_->voice,&QPushButton::clicked,this,&MapPage::voiceControlRequested);
        connect(trip_->mic,&QPushButton::clicked,this,&MapPage::voiceControlRequested);trip_->mic->hide();
        connect(search_->clear,&QPushButton::clicked,this,[this]{closeSearch();clearDestination();search_->input->setFocus();});
        connect(search_->input,&QLineEdit::textEdited,this,[this](const QString& text){if(text.trimmed().isEmpty()) {closeResults();return;}searchDelay_.start();});
        connect(search_->input,&QLineEdit::returnPressed,this,[this]{
            searchDelay_.stop();if(resultsOpen_&&results_->list->currentRow()>=0&&searched_==search_->input->text().trimmed()) selectPoi(results_->list->currentRow());else searchPois(true);});
        auto* down=new QShortcut(QKeySequence(Qt::Key_Down),search_->input);down->setContext(Qt::WidgetShortcut);
        connect(down,&QShortcut::activated,this,[this]{if(resultsOpen_&&results_->list->count()){results_->list->setCurrentRow(0);results_->list->setFocus();}});
        connect(results_->list,&QListWidget::itemClicked,this,[this](QListWidgetItem* item){selectPoi(results_->list->row(item));});
        connect(results_->list,&QListWidget::itemActivated,this,[this](QListWidgetItem* item){selectPoi(results_->list->row(item));});
        connect(place_->adjust,&QPushButton::clicked,this,[this]{setAdjusting(!adjusting_);});
        connect(place_->star,&QPushButton::clicked,this,[this]{if(const auto& end=flow_->endPoint())emit favoriteRequested(*end,destination_&&destination_->picked()?QString():endText());});
        connect(routes_->back,&QPushButton::clicked,this,&MapPage::leaveRoute);
        for(int i=0;i<kChoices;++i)connect(routes_->cards[i],&QPushButton::clicked,this,[this,i]{chooseRoute(i);});
        routes_->source->addItem("模拟定位",false);routes_->source->addItem("真实定位",true);
        routes_->source->setToolTip("模拟定位：沿路线行驶并加漂移，可拖动；真实定位：系统 GeoClue2 定位服务");
#ifndef P1_GEOCLUE2_AVAILABLE
        if(auto* model=qobject_cast<QStandardItemModel*>(routes_->source->model())) {auto* item=model->item(1);item->setEnabled(false);
            item->setToolTip("本程序构建时缺少 Qt6::DBus，未包含 GeoClue2 定位");}
#endif
        connect(empty_->online,&QPushButton::clicked,this,[this]{emit pageRequested("online");});
        connect(empty_->download,&QPushButton::clicked,this,[this]{emit pageRequested("offline");});
        connect(empty_->import,&QPushButton::clicked,this,[this]{emit pageRequested("import");});
        connect(empty_->choose,&QPushButton::clicked,this,[this]{datasets_->popup(empty_->choose->mapToGlobal(QPoint(0,empty_->choose->height())));});
    }
    Stage stage() const {
        if(!map_) return Stage::Empty;
        if(drive_&&drive_->active()) return Stage::Drive;
        if(!flow_->startPoint()||!flow_->endPoint()) return flow_->endPoint()?Stage::Place:Stage::Browse;
        return routeReady()?Stage::Route:Stage::Place;
    }
    static void reveal(QWidget* w,bool on) {if(w->isHidden()==on)w->setVisible(on);}
    // Contents and visibility of every panel, from the current state.
    void refreshPanels() {
        if(!drive_) return;
        const Stage now=stage();const bool shown=!bare_,driving=now==Stage::Drive;
        if(now!=Stage::Place&&adjusting_) {adjusting_=false;place_->setAdjusting(false);}
        reveal(brand_,shown);reveal(search_,shown&&(now==Stage::Browse||now==Stage::Place));
        reveal(results_,shown&&resultsOpen_&&!search_->isHidden());reveal(place_,shown&&now==Stage::Place&&!resultsOpen_);
        reveal(routes_,shown&&now==Stage::Route);reveal(guide_,shown&&driving);reveal(speed_,shown&&driving&&!drive_->arrived());
        reveal(empty_,shown&&now==Stage::Empty&&!flow_->busy()&&!restoring_);
        for(QWidget* w:std::initializer_list<QWidget*>{compass_,layersPanel_,zoomPanel_,locatePanel_}) reveal(w,shown&&(now!=Stage::Empty||w==layersPanel_));
        reveal(trip_,shown&&driving);
        if(now==Stage::Place) {
            nameDestination();const QPointF end=*flow_->endPoint();QString distance;
            if(const auto from=origin();from.second!=Origin::View) distance=(from.second==Origin::Mine?QStringLiteral("距我的位置 %1"):QStringLiteral("距起点 %1")).arg(distanceText(data::poiDistanceMeters(from.first.y(),from.first.x(),end.y(),end.x())));
            else distance=QStringLiteral("起点：我的位置");
            place_->setPlace(destination_->name,destination_->address,distance);place_->setPlanning(flow_->busy()||planAfterLocate_);
            place_->setFavorite(isFavorite(end));
        }
        if(now==Stage::Route) refreshRoutes();
        if(driving) refreshDrive();else {reveal(lanes_,false);reveal(road_,false);}
        refreshSource();placeOverlays();
        if(announced_!=driving) {announced_=driving;emit navigatingChanged(driving);}
    }
    // 端点名称：应用层或搜索给出；端点被改到别处后回到“地图选点”。
    static bool same(QPointF a,QPointF b) {return QLineF(a,b).length()<1e-7;}
    void nameDestination() {
        const QPointF end=*flow_->endPoint();
        if(destination_&&same(destination_->geo,end)) return;
        destination_=NamedPlace{end,pickedName(),describe(end)};
    }
    QString endText() const {
        if(!flow_->endPoint()) return {};
        return destination_&&same(destination_->geo,*flow_->endPoint())?destination_->name:pickedName();
    }
    QString startText() const {
        if(!flow_->startPoint()) return {};
        if(startIsMine()) return QStringLiteral("我的位置");
        return departure_&&same(departure_->geo,*flow_->startPoint())&&!departure_->name.isEmpty()?departure_->name:pickedName();
    }
    static QString pickedName() {return QStringLiteral("地图选点");}
    bool startIsMine() const {return myStart_&&flow_->startPoint()&&*myStart_==*flow_->startPoint();}
    // 附近道路名与坐标。
    QString describe(QPointF geo) const {
        const auto road=roadNear(geo);const QString at=QStringLiteral("%1, %2").arg(geo.y(),0,'f',5).arg(geo.x(),0,'f',5);
        return road.isEmpty()?at:QStringLiteral("%1附近 · %2").arg(road,at);
    }
    QString roadNear(QPointF geo) const {
        const auto& network=flow_->state().network;if(!network||!network->roads||!network->model) return {};
        const auto node=network->model->snap({geo.y(),geo.x()},algorithms::roadmodel::Profile::General,false,120);if(!node) return {};
        const auto& roads=*network->roads;const quint32 first=roads.outgoingEdgeFirst(quint32(*node)),count=roads.outgoingEdgeCount(quint32(*node));
        for(quint32 k=0;k<count;++k) {const auto name=roads.displayName(roads.edgeAt(first+k).way);if(!name.isEmpty()) return name;}
        return {};
    }
    static QString addressOf(const data::OsmPoi& poi) {
        QString text;const auto tag=[&](const char* key){for(const auto& t:poi.tags)if(t.first==QLatin1String(key))return t.second;return QString();};
        for(const char* key:{"addr:city","addr:district","addr:street"}) text+=tag(key);
        if(const auto number=tag("addr:housenumber");!number.isEmpty()&&!tag("addr:street").isEmpty()) text+=number+(number.back().isDigit()&&text.back().unicode()>=0x2E80?QStringLiteral("号"):QString());
        return text;
    }
    static QString kindName(const data::OsmPoi& poi) {
        static const QHash<QString,QString> names{{"museum","博物馆"},{"gallery","美术馆"},{"library","图书馆"},{"theatre","剧院"},{"attraction","景点"},{"viewpoint","观景点"},{"park","公园"},{"garden","花园"},
            {"hotel","酒店"},{"hostel","旅舍"},{"restaurant","餐厅"},{"cafe","咖啡馆"},{"fast_food","快餐"},{"bar","酒吧"},{"food_court","美食广场"},{"school","学校"},{"kindergarten","幼儿园"},{"university","大学"},{"college","学院"},
            {"hospital","医院"},{"clinic","诊所"},{"pharmacy","药店"},{"doctors","诊所"},{"parking","停车场"},{"parking_entrance","停车场入口"},{"fuel","加油站"},{"charging_station","充电站"},{"bank","银行"},{"atm","取款机"},
            {"supermarket","超市"},{"convenience","便利店"},{"mall","购物中心"},{"station","车站"},{"subway_entrance","地铁口"},{"bus_station","客运站"},{"bus_stop","公交站"},{"toilets","卫生间"},{"police","派出所"},{"post_office","邮局"},
            {"townhall","政府机构"},{"place_of_worship","宗教场所"},{"sports_centre","体育中心"},{"stadium","体育场"},{"marketplace","市场"},{"cinema","电影院"},{"zoo","动物园"},{"information","信息点"}};
        return names.value(poi.kind,poi.kind.isEmpty()||poi.kind=="yes"?poi.category:poi.kind);
    }
    static QString placeAddress(const data::OsmPoi& poi) {const auto address=addressOf(poi);return address.isEmpty()?kindName(poi):address;}
    enum class Origin {Mine,Start,View};
    // 距离与搜索排序的参照点。
    std::pair<QPointF,Origin> origin() const {
        if(flow_->startPoint()) return {*flow_->startPoint(),startIsMine()?Origin::Mine:Origin::Start};
        if(mine_) return {mine_->geo,Origin::Mine};
        return {geoPoint({.5,.5}),Origin::View};
    }
    bool isFavorite(QPointF geo) const {return std::any_of(favorites_.cbegin(),favorites_.cend(),[geo](QPointF f){return QLineF(f,geo).length()<2e-4;});}
    // Sets an endpoint without the workflow's own prompt: the card says what to do next.
    void setEndpointQuietly(bool start,QPointF geo) {const QScopedValueRollback quiet(quiet_,true);flow_->setEndpoint(start,geo);}
    void choosePlace(QPointF geo,const QString& name,const QString& address,bool fly=true) {
        resultsOpen_=false;pois_.clear();selectedPoi_=-1;canvas_->setProperty("poiCount",0);
        destination_=NamedPlace{geo,name,address};setEndpointQuietly(false,geo);emit endpointNamed(false,geo,name);
        search_->input->setText(name);canvas_->setFocus();refreshPanels();
        if(fly) flyTo(mapProject(geo),std::min(view_.width(),canvas_->width()*1.3));
    }
    void clearDestination() {
        if(!flow_->endPoint()) {refreshPanels();return;}
        const auto start=flow_->startPoint();const QScopedValueRollback quiet(quiet_,true);
        flow_->clearEndpoints();destination_.reset();search_->input->clear();if(start) flow_->setEndpoint(true,*start);
        refreshPanels();schedule();
    }
    // Back to the destination card: the endpoints stay, the route goes.
    void leaveRoute() {if(flow_->busy()) flow_->cancel();if(flow_->endPoint()) setEndpointQuietly(false,*flow_->endPoint());refreshPanels();}
    void setAdjusting(bool on) {
        if(on==adjusting_||(on&&stage()!=Stage::Place)) return;
        adjusting_=on;place_->setAdjusting(on);
        if(on) flyTo(mapProject(*flow_->endPoint()),view_.width());
        schedule();
    }
    void movePlaceToCrosshair() {
        const QPointF at=focus(),geo=geoPoint({at.x()/canvas_->width(),at.y()/canvas_->height()});
        // Close to the chosen place it is still that place, further away a point on the map.
        const auto before=destination_;const bool near=before&&!before->picked()&&data::poiDistanceMeters(before->geo.y(),before->geo.x(),geo.y(),geo.x())<=300;
        const QString name=near?(before->name.endsWith(QStringLiteral("附近"))?before->name:before->name+QStringLiteral("附近")):pickedName();
        destination_=NamedPlace{geo,name,describe(geo)};setEndpointQuietly(false,geo);
        if(near) emit endpointNamed(false,geo,name);
        search_->input->setText(name);refreshPanels();
    }
    void planFromCard() {
        if(flow_->busy()||!flow_->endPoint()) return;
        setAdjusting(false);
        // Without a chosen start the route begins at the user's own location.
        if(mine_&&(!flow_->startPoint()||startIsMine())) {myStart_=mine_->geo;setEndpointQuietly(true,mine_->geo);}
        if(flow_->startPoint()) {plan();return;}
        planAfterLocate_=true;locateAsStart_=true;locateMe();refreshPanels();
    }
    // ── 路线方案 ──
    // 同一对起终点在各种模式下的路线；路网相同时共用。
    void compareRoutes() {
        const auto& state=flow_->state();const int shown=choiceOf(state.routeMode);
        if(choices_[shown].ready&&choices_[shown].result.route==state.route) return;
        compareCancel_->store(true);auto token=std::make_shared<std::atomic_bool>(false);compareCancel_=token;
        choices_={};Choice& current=choices_[shown];current.result=state;current.ready=true;
        current.result.origin=flow_->startPoint();current.result.destination=flow_->endPoint();current.result.ok=true;current.result.message=flow_->status();
        app::RoutePlanRequest request{*flow_->startPoint(),*flow_->endPoint(),{},flow_->routeAlgorithm(),{}};
        if(const auto network=flow_->networkForOtherModes()) request.known=app::RoutePlanRequest::Known{network,state.loadedArea,false,0};
        auto* watcher=new QFutureWatcher<Choices>(this);if(compare_) {compare_->disconnect(this);connect(compare_,&QFutureWatcherBase::finished,compare_,&QObject::deleteLater);}compare_=watcher;
        connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,token]{
            watcher->deleteLater();if(compare_==watcher)compare_=nullptr;if(token->load()) return;
            const auto done=watcher->result();int ready=0;
            for(int i=0;i<kChoices;++i) {if(!choices_[i].ready) choices_[i]=done[i];else choices_[i].guidance=done[i].guidance;ready+=choices_[i].ready;}
            canvas_->setProperty("routeChoices",ready);
            if(stage()==Stage::Route) {refreshRoutes();placeOverlays();if(!following_&&routeGroups().size()>1)fitResults();schedule();}
        });
        watcher->setFuture(QtConcurrent::run([map=map_,request,shown,current=current.result,token]() mutable {
            Choices out;out[shown].guidance=map->describe(current);
            for(int i=0;i<kChoices&&!token->load();++i) {
                if(i==shown||!map->info().routeModes.contains(kCardModes[i])) continue;
                Choice& other=out[i];request.mode=kCardModes[i];
                try {other.result=map->planRoute(request,token);other.ready=other.result.ok&&other.result.route.size()>=2;
                     if(other.ready) other.guidance=map->describe(other.result);}
                catch(const std::exception& e) {other.problem=QString::fromUtf8(e.what());}
            }
            return out;
        }));
    }
    // 可选的路线，下标同 kCardModes；走同一条路的模式合为一组，每组一张卡片。
    QVector<QVector<int>> routeGroups() const {
        QVector<QVector<int>> groups;
        if(const auto& now=choices_[choiceOf(flow_->state().routeMode)];!now.ready||now.result.route!=flow_->state().route) return groups;
        const auto same=[this](int a,int b){const auto &x=choices_[a].result,&y=choices_[b].result;return std::abs(x.distanceM-y.distanceM)<1&&x.route.size()==y.route.size();};
        for(int i=0;i<kChoices;++i) {
            if(!choices_[i].ready) continue;
            const auto known=std::find_if(groups.begin(),groups.end(),[&](const auto& group){return same(group.front(),i);});
            if(known==groups.end()) groups.append(QVector<int>{i});else known->append(i);
        }
        return groups;
    }
    static QString viaRoads(const app::guidance::RouteGuidance& guidance) {
        QStringList order;QHash<QString,double> length;
        for(const auto& road:guidance.roads) if(!road.name.isEmpty()) {if(!length.contains(road.name))order.append(road.name);length[road.name]+=road.toM-road.fromM;}
        QStringList longest=order;std::stable_sort(longest.begin(),longest.end(),[&](const QString& a,const QString& b){return length[a]>length[b];});
        longest=longest.mid(0,3);order.removeIf([&](const QString& name){return !longest.contains(name);});return order.join(QStringLiteral(" · "));
    }
    static double driveSeconds(double metres) {return metres/8.33;}  // 平均 30 km/h，没有按限速的估算时使用
    static double secondsOf(const Choice& choice) {
        if(choice.result.travelSeconds>=0) return choice.result.travelSeconds;
        return choice.guidance.vertexS.isEmpty()?driveSeconds(choice.result.distanceM):choice.guidance.vertexS.back();
    }
    static QColor routeColour(const MapColors& colors,int choice) {return choice==0?colors.route:choice==1?colors.routeAlt:choice==2?colors.routeShort:colors.routeAny;}
    void refreshRoutes() {
        routes_->setEndpoints(startText(),endText());
        const int shown=choiceOf(flow_->state().routeMode);const auto groups=routeGroups();const auto colors=mapColors(theme_.isDark());
        for(auto* card:routes_->cards) card->hide();
        for(const auto& group:groups) {
            const int i=group.front();const auto& choice=choices_[i];auto* widget=routes_->cards[i];
            RouteChoice card;QStringList titles;for(const int k:group) if(app::isDriving(kCardModes[k])||group.size()==1) titles.append(app::routeModeTitle(kCardModes[k]));
            card.title=titles.join(QStringLiteral(" · "));card.colour=routeColour(colors,i);
            card.recommended=group==groups.front()&&groups.size()>1&&titles.size()<3&&app::isDriving(kCardModes[i]);card.metres=choice.result.distanceM;card.seconds=secondsOf(choice);
            card.via=viaRoads(choice.guidance);if(card.via.isEmpty()) card.via=app::isDriving(kCardModes[i])?QStringLiteral("只走机动车道路"):QStringLiteral("含步行和骑行道路");
            const int turns=int(std::count_if(choice.guidance.maneuvers.cbegin(),choice.guidance.maneuvers.cend(),[](const auto& m){return !app::guidance::maneuverAction(m.kind).isEmpty();}));
            const QString turning=choice.guidance.roads.isEmpty()?QString():QStringLiteral("转向 %1 次").arg(turns);
            if(choice.result.signalJunctions>=0) {card.note=QStringLiteral("红绿灯 %1 个").arg(choice.result.signalJunctions);card.detail=turning;} else card.note=turning;
            widget->setCompact(groups.size()>2);widget->setChecked(group.contains(shown));widget->setChoice(card);widget->show();
        }
        QString problem;for(int i=0;i<kChoices&&problem.isEmpty();++i) if(!choices_[i].problem.isEmpty()) problem=QStringLiteral("没有“%1”：%2").arg(app::routeModeTitle(kCardModes[i]),choices_[i].problem);
        routes_->setNote(flow_->state().notice,problem.isEmpty()?map_->info().routeModeLimitation:problem);
        const bool allowed=canNavigate();routes_->start->setEnabled(allowed&&!flow_->busy());
        routes_->start->setToolTip(allowed?QString():map_->info().limitation);
    }
    void chooseRoute(int index) {
        const auto groups=routeGroups();
        const auto group=std::find_if(groups.cbegin(),groups.cend(),[index](const auto& g){return g.contains(index);});
        if(flow_->busy()||group==groups.cend()||group->contains(choiceOf(flow_->state().routeMode))) {refreshRoutes();return;}
        const auto result=choices_[index].result;
        {const QSignalBlocker block(flow_);flow_->setRouteMode(kCardModes[index]);} // openRoute() reports both changes
        const QScopedValueRollback quiet(quiet_,true);flow_->openRoute(result);
        if(auto* action=routeModeAction(kCardModes[index])) action->setChecked(true);
        refreshPanels();schedule();
    }
    // ── 导航中的面板 ──
    void refreshDrive() {
        using contracts::GuidanceKind;
        const auto& snapshot=drive_->snapshot();const auto& plan=drive_->guidance();const bool arrived=drive_->arrived();
        const QString phase=drive_->phase(),name=endText();
        const double total=plan.totalM>0?plan.totalM:flow_->state().distanceM;
        const auto remaining=snapshot?snapshot->remainingDistanceM:std::nullopt;
        const auto along=remaining?std::optional(std::clamp(total-*remaining,0.,total)):std::nullopt;
        const app::guidance::RoadSpan* approach=nullptr;auto kind=GuidanceKind::Unknown;double ahead=0;
        if(arrived) guide_->setGuidance(GuidanceKind::ArriveDestination,std::nullopt,QStringLiteral("已到达\n")+name,1);
        else if(!along||!snapshot->guidance) guide_->setGuidance(GuidanceKind::ContinueStraight,std::nullopt,phase,0);
        else {
            kind=snapshot->guidance->kind;ahead=snapshot->guidance->distanceToManeuverM;
            const QString action=app::guidance::maneuverAction(kind);const double at=*along+ahead;
            int index=-1;for(int i=0;i<plan.maneuvers.size();++i) if(index<0||std::abs(plan.maneuvers[i].atM-at)<std::abs(plan.maneuvers[index].atM-at)) index=i;
            if(action.isEmpty()||index<0) {
                const bool close=ahead<=100;kind=close?GuidanceKind::ArriveDestination:GuidanceKind::ContinueStraight;
                const double from=plan.maneuvers.isEmpty()||!action.isEmpty()?0:plan.maneuvers.back().atM;
                guide_->setGuidance(kind,ahead,close?QStringLiteral("即将到达")+name:QStringLiteral("直行，到达目的地"),1-ahead/std::max(1.,total-from));
            } else {
                const auto& m=plan.maneuvers[index];const double from=index>0?plan.maneuvers[index-1].atM:0;
                const QString into=m.roadName.isEmpty()?QString():QStringLiteral("进入")+m.roadName;
                if(ahead<=35) guide_->setGuidance(kind,std::nullopt,QStringLiteral("现在%1\n%2").arg(action,into).trimmed(),1);
                else guide_->setGuidance(kind,ahead,action+into,1-ahead/std::max(1.,m.atM-from));
                approach=app::guidance::roadAt(plan,std::max(0.,m.atM-1));
            }
        }
        guide_->setState(phase,along&&!arrived&&!phase.startsWith(QStringLiteral("导航中"))&&!drive_->paused());
        const bool lanes=approach&&!approach->turnLanes.isEmpty()&&ahead<=400&&*along>=approach->fromM-80&&approach->turnLanes.size()<=9
            &&std::any_of(approach->turnLanes.cbegin(),approach->turnLanes.cend(),[&](const QString& lane){return app::guidance::laneServes(lane,kind);});
        if(lanes) lanes_->setLanes(approach->turnLanes,kind);
        reveal(lanes_,lanes&&!bare_);
        int limit=0;if(along) for(const auto& span:plan.speedLimits) if(*along>=span.fromM&&*along<span.toM) limit=span.kmh;
        speed_->setSpeed(snapshot&&snapshot->currentPosition&&snapshot->currentPosition->speedMps?std::optional(*snapshot->currentPosition->speedMps*3.6):std::nullopt,limit);
        const auto* road=along?app::guidance::roadAt(plan,*along):nullptr;
        road_->setRoad(road?road->name:QString());reveal(road_,!bare_&&!arrived&&road&&!road->name.isEmpty()&&recenter_->isHidden());
        trip_->setDestination(name);
        const auto seconds=arrived?std::optional(0.):remaining?std::optional(snapshot->remainingDurationSec.value_or(driveSeconds(*remaining))):std::nullopt;
        trip_->setProgress(arrived?std::optional(0.):remaining,seconds,arrived?1:along?*along/std::max(1.,total):0);
        // Pause and speed only apply to the simulation.
        const bool real=drive_->real()||(arrived&&realSelected());
        trip_->pause->setVisible(!real&&!arrived);trip_->speed->setVisible(!real&&!arrived);
        trip_->pause->setIconName(drive_->paused()?"play":"pause");trip_->pause->setToolTip(drive_->paused()?QStringLiteral("继续行驶"):QStringLiteral("暂停行驶"));trip_->pause->setAccessibleName(trip_->pause->toolTip());
        trip_->stop->setText(arrived?QStringLiteral("完成"):QStringLiteral("结束导航"));
        updateSurfaces(along);
    }
    // 前后一小段路上标注了车道数的路面，3D 视角里画在路线下面。
    void updateSurfaces(std::optional<double> along) {
        surfaces_.clear();const auto& plan=drive_->guidance();const auto& route=flow_->state().route;
        if(!along||!city_||plan.vertexM.size()!=route.size()) return;
        const double from=std::max(0.,*along-60),to=std::min(plan.totalM,*along+500);
        const auto at=[&](double m){const int k=std::clamp(int(std::upper_bound(plan.vertexM.cbegin(),plan.vertexM.cend(),m)-plan.vertexM.cbegin())-1,0,int(route.size())-2);
            const double length=plan.vertexM[k+1]-plan.vertexM[k];return mapProject(route[k]+(route[k+1]-route[k])*(length>0?std::clamp((m-plan.vertexM[k])/length,0.,1.):0.));};
        for(const auto& road:plan.roads) {
            const double a=std::max(from,road.fromM),b=std::min(to,road.toM);if(road.lanes<1||road.lanes>12||b-a<1) continue;
            RoadSurface surface{{at(a)},road.lanes};
            for(int i=0;i<route.size();++i) if(plan.vertexM[i]>a&&plan.vertexM[i]<b) surface.world.append(mapProject(route[i]));
            surface.world.append(at(b));surfaces_.append(surface);
        }
    }
    void refreshSource() {
        const auto bars=[](double accuracy){return accuracy<=0?2:accuracy<=15?4:accuracy<=40?3:accuracy<=150?2:1;};
        if(drive_->active()) {
            // Simulated vs real must stay explicit (design.md).
            const bool real=drive_->real()||(drive_->arrived()&&realSelected());
            if(!real) brand_->setSource(QStringLiteral("模拟定位"),4);
            else brand_->setSource(QStringLiteral("真实定位"),drive_->recentFixes().isEmpty()?0:bars(drive_->recentFixes().back().horizontalAccuracyM));
            brand_->setToolTip(drive_->sourceError());return;
        }
        brand_->setToolTip({});
        if(mine_) brand_->setSource(QStringLiteral("系统定位"),bars(mine_->accuracyM));
        else if(myStart_) brand_->setSource(QStringLiteral("IP 定位"),1);
        else brand_->setSource(QStringLiteral("未定位"),0);
    }
    void setSpeed(double multiplier) {multiplier_=multiplier;trip_->speed->setText(QStringLiteral("%1×").arg(multiplier));drive_->setSpeedMultiplier(multiplier);}
    // ── 摆放 ──
    // 左侧面板占去的宽度；没有面板时为 0。
    int leftEdge() const {
        const Panel* panel=!routes_->isHidden()?static_cast<Panel*>(routes_):!place_->isHidden()?static_cast<Panel*>(place_):!guide_->isHidden()?static_cast<Panel*>(guide_):nullptr;
        return panel?panel->visible().right():0;
    }
    // 屏幕上没有被左侧面板盖住的部分的中心。
    QPointF focus() const {return {(leftEdge()+canvas_->width())/2.,canvas_->height()/2.};}
    void placeOverlays() {
        const int W=canvas_->width(),H=canvas_->height();if(W<80||H<80||!drive_) return;
        const int left=W<1100?16:overlay::kLeft,top=H<600?14:overlay::kTop,column=std::min(overlay::kColumn,W-2*left);
        brand_->place({left,top,brand_->width()-2*kPanelShadow,46});
        int y=top+46+20;
        search_->place({left,y,column,64});
        const int below=y+64+14;
        results_->place({left,below,column,results_->heightFor(H-below-20)});
        place_->place({left,below,column,place_->sizeHint().height()-2*kPanelShadow});
        {const int want=routes_->sizeHint().height()-2*kPanelShadow;const bool tight=want>H-y-16;
         if(!routes_->isHidden()) brand_->setHidden(tight||bare_);
         const int from=tight?top:y;routes_->place({left,from,column,std::min(want,H-from-12)});}
        const int guideWidth=std::min(overlay::kGuidance,W-2*left);
        guide_->place({left,y,guideWidth,153});speed_->place({left,y+153+17,speed_->widthNeeded(),92});
        const int laneWidth=lanes_->widthNeeded();
        lanes_->place({std::max((W-laneWidth)/2+30,left+guideWidth+16),top+6,laneWidth,87});
        const int right=W-left,roadWidth=road_->widthNeeded();
        road_->place({(W-roadWidth)/2,H-27-46,roadWidth,46});
        recenter_->setGeometry((W-160)/2,H-27-48,160,48);
        const int compass=63+2*kPanelShadow;compass_->setGeometry(right-63-kPanelShadow+3,top+4-kPanelShadow,compass,compass);
        layersPanel_->place({right-57,top+86,57,57});
        const int locateTop=H-64-57;locatePanel_->place({right-57,locateTop,57,57});zoomPanel_->place({right-57,locateTop-14-114,57,114});
        empty_->resize(420+2*kPanelShadow,empty_->sizeHint().height());empty_->move((W-empty_->width())/2,std::max(0,(H-empty_->height())/2));
        if(!toast_->isHidden()) {
            // Below the left column, or beside it when that is too tall.
            const Panel* panel=!routes_->isHidden()?static_cast<Panel*>(routes_):!place_->isHidden()?static_cast<Panel*>(place_):!results_->isHidden()?static_cast<Panel*>(results_):nullptr;
            const int middle=!road_->isHidden()?road_->visible().left():!recenter_->isHidden()?recenter_->x():W-340;
            int x=left;auto size=toast_->sizeFor(std::max(240,std::min(620,middle-x-16)));
            if(panel&&panel->visible().bottom()+10>H-24-size.height()) {x=panel->visible().right()+16;size=toast_->sizeFor(std::max(240,std::min(620,W-x-340)));}
            toast_->place({x,H-26-size.height(),size.width(),size.height()});
        }
        if(!confirm_->isHidden()) {
            confirm_->fit(std::min(W,900));const int bottom=!road_->isHidden()?road_->visible().top()-12:H-24;
            confirm_->move((W-confirm_->width())/2,bottom-confirm_->height()+kPanelShadow);confirm_->raise();
        }
        canvas_->setProperty("mapStage",int(stage()));
    }
    QVector<QRectF> coveredAreas() const {
        QVector<QRectF> out;
        for(const Panel* p:std::initializer_list<const Panel*>{brand_,search_,results_,place_,routes_,guide_,speed_,lanes_,road_,toast_,layersPanel_,zoomPanel_,locatePanel_}) if(!p->isHidden()) out.append(p->visible());
        return out;
    }
    // ── 视图移动 ──
    void flyTo(QPointF centre,double width) {
        stopFollow();const QSizeF size=canvas_->size();if(size.width()<2) return;
        const QPointF shift(width*(focus().x()/size.width()-.5),0);const double height=width*size.height()/size.width();
        flyTo(QRectF(centre-shift-QPointF(width/2,height/2),QSizeF(width,height)));
    }
    void flyTo(QRectF target) {
        stopFollow();flyTimer_.stop();
        const auto from=camera().view;
        // Animated only while the map is drawn live, and only over distances that stay readable.
        const bool near=QLineF(from.center(),target.center()).length()<6*std::max(from.width(),target.width())&&target.width()/from.width()<30&&from.width()/target.width()<30;
        if(!canvas_->live()||!isVisible()||!near||!pyramidBase_.width()) {view_=target;clampView();schedule();regionTimer_.start();return;}
        flyFrom_=from;flyTarget_=target;flyStart_=now();flyTimer_.start();
    }
    void flyStep() {
        const double x=std::min(1.,(now()-flyStart_)/.45),t=x*x*(3-2*x);
        const double width=flyFrom_.width()*std::pow(flyTarget_.width()/flyFrom_.width(),t),height=flyFrom_.height()*std::pow(flyTarget_.height()/flyFrom_.height(),t);
        // The centre moves with the scale, so that a point both views share stays in place.
        const double k=std::abs(flyTarget_.width()-flyFrom_.width())<1e-6*flyFrom_.width()?t:(width-flyFrom_.width())/(flyTarget_.width()-flyFrom_.width());
        const QPointF centre=flyFrom_.center()+(flyTarget_.center()-flyFrom_.center())*k;
        view_=QRectF(centre-QPointF(width/2,height/2),QSizeF(width,height));
        if(x>=1) {flyTimer_.stop();view_=flyTarget_;clampView();schedule();regionTimer_.start();return;}
        updateTilt();showView();render();
    }
    void northUp() {
        if(!map_) return;
        if(following_) stopFollow();
        tiltFrom_=pitch_;turnFrom_=bearing_;cityBearing_=0;
        if(tilted_) startTilt();else {bearing_=0;schedule();}
    }
    // ── 提示 ──
    void refreshToast() {
        const QString text=canvas_->property("mapNotice").toString();
        QString shown,icon="info";
        if(!spoken_.isEmpty()) {shown=spoken_;icon="sound";}
        else if(text==regionStatus_&&text==TilePyramid::preparingText()&&!slowLoading_) shown=toast_->isHidden()?QString():shownToast_==text?text:QString();
        else if(text!=quietStatus_||text.isEmpty()) {shown=text;if(!voiceStatus_.isEmpty()&&text==voiceStatus_) icon="mic";}
        if(flow_->busy()&&!place_->isHidden()&&shown==flow_->status()) shown.clear(); // the button shows it
        shownToast_=shown;if(!shown.isEmpty()) toast_->setMessage(icon,shown);
        reveal(toast_,!shown.isEmpty());placeOverlays();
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
        if(ip) {mine_.reset();if(!navigating){setEndpointQuietly(true,geo);myStart_=geo;}}
        else mine_=UserFix{geo,p.accuracyM.value_or(0.0),false};
        // 语音“定位我的位置/从这里出发”：系统定位结果也设为起点（导航中不改起点）。
        const bool asStart=std::exchange(locateAsStart_,false);
        if(asStart&&!ip&&!navigating) {setEndpointQuietly(true,geo);myStart_=geo;}
        canvas_->setProperty("myLocationIsStart",ip&&!navigating);
        const bool planning=std::exchange(planAfterLocate_,false);
        flyTo(mapProject(geo),view_.width());
        const QString accuracy=p.accuracyM?(*p.accuracyM>=1000?QStringLiteral("%1 km").arg(*p.accuracyM/1000,0,'f',1):QStringLiteral("%1 m").arg(*p.accuracyM,0,'f',0)):QStringLiteral("未知");
        workflowStatus_=ip?QStringLiteral("已按 IP 定位%1（%2，城市级，可能偏差数公里）%3").arg(p.place.isEmpty()?QString():QStringLiteral("到 ")+p.place,p.provider,
                               navigating?QStringLiteral("；导航中，未修改起点"):QStringLiteral("，已设为起点"))
                           :QStringLiteral("已定位到我的位置（系统定位，精度约 %1）").arg(accuracy);
        if(ip&&!locator_->systemProblem().isEmpty()) workflowStatus_+=QStringLiteral("；系统定位：")+locator_->systemProblem();
        lastStatus_=flow_->status();  // keep this message instead of the workflow's endpoint prompt
        noticeTimer_.stop();updateNotice();noticeTimer_.start();
        refreshPanels();
        if(planning&&!navigating) plan();
        if(asStart) emit myLocationFound(geo,!navigating,ip);
    }
    void updateNotice() {
        // Buildings that are being tried again must not hide what the user has to act on.
        const bool buildingsFirst=city_&&!buildingStatus_.isEmpty()&&(workflowStatus_.isEmpty()||!buildings_.retrying());
        const QString text=!regionStatus_.isEmpty()?regionStatus_:buildingsFirst?buildingStatus_:workflowStatus_;
        if(regionStatus_!=TilePyramid::preparingText()) {toastDelay_.stop();slowLoading_=false;}else if(!toastDelay_.isActive()&&!slowLoading_) toastDelay_.start();
        canvas_->setProperty("mapNotice",text);refreshToast();
    }
    MapCamera camera() const {
        return {aspectView(view_.isValid()?view_:QRectF(-500,-500,1000,1000),canvas_->size()),canvas_->size(),pitch_,bearing_};
    }
    // A layer picked by the user. Flat while driving: later navigations of this run stay flat.
    void chooseCity(bool on) {
        if(on)autoTilt_=true;else if(drive_->active())autoTilt_=false;
        setCity(on);
    }
    // The 3D city layer. Without a GPU the CPU emulates the OpenGL it needs.
    // It tilts only while the map is close enough for buildings; further out it is the flat map.
    void setCity(bool on,bool atOnce=false) {
        on=on&&renderer::gpuInfo().openGl&&(!map_||map_->info().buildings3d);const bool changed=on!=city_;if(!on)stopFollow();
        city_=on;(on?cityLayer_:flatLayer_)->setChecked(true);canvas_->setProperty("map3d",on);updateLive();
        if(changed) {
            layerButton_->setAccented(on);cityPitch_=followPitch_=kStartTilt;cityBearing_=0;labels_.invalidate();updateVehicle();updateNotice();
            if(on&&drive_&&drive_->active()){startFollow();return;}
            QStringList notes;
            if(on&&map_&&!closeEnough())notes+="放大地图后显示 3D 建筑";
            if(on&&!renderer::gpuInfo().available&&!std::exchange(emulationNoted_,true))notes+="没有 GPU，3D 由处理器绘制，可能较慢";
            if(!notes.isEmpty()){workflowStatus_=notes.join("。");noticeTimer_.start();updateNotice();}
        }
        if(changed)schedule();
        if(atOnce&&!on&&(tilted_||pitch_!=0||bearing_!=0)){tilted_=false;endTilt();}
    }
    // The flat map is drawn live only when the GPU switch is on; the 3D city always is,
    // until the map lies flat again.
    void updateLive() {
        const bool on=gpuOn_||city_||pitch_!=0||bearing_!=0;
        if(on==canvas_->live()) return;
        canvas_->setLive(on);canvas_->setProperty("gpuActive",on);
        // The CPU path starts again from the current base map.
        cache_=tile_=QImage();key_.clear();tileKey_.clear();schedule();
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
        updateLive();showView();render();regionTimer_.start();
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
    bool realSelected() const {return routes_->source->currentData().toBool();}
    // Buttons follow what the open map supports; the tooltip gives the reason.
    void applyCapabilities() {
        const auto info=map_?map_->info():app::MapInfo{};const auto reason=info.limitation;
        algorithmMenu_->setEnabled(info.routeAlgorithms);algorithmMenu_->menuAction()->setToolTip(info.routeAlgorithms?QString():reason);
        for(const auto mode:app::kRouteModes) if(auto* action=routeModeAction(mode)) {
            const bool on=info.routeModes.contains(mode);action->setEnabled(on);action->setToolTip(on?QString():info.routeModeLimitation);}
        if(!info.buildings3d) setCity(false,true);
        const auto& gpu=renderer::gpuInfo();const QString missing=!info.buildings3d?info.buildings3dLimitation:gpu.openGl?QString():gpu.reason;
        cityLayer_->setEnabled(missing.isEmpty());
        cityLayer_->setText(missing.isEmpty()?QStringLiteral("3D 城市图层"):QStringLiteral("3D 城市图层（%1）").arg(missing));
        canvas_->setProperty("mapName",info.name);
        updateNavigationControls();updateTrackActions();
    }
    bool canNavigate() const {return map_&&map_->info().navigation;}
    void startNavigation() {
        if(!routeReady()) return;
        if(!canNavigate()) {fitResults();workflowStatus_=map_?map_->info().limitation:QString();noticeTimer_.stop();updateNotice();noticeTimer_.start();return;}
        drive_->setSpeedMultiplier(multiplier_);fitted_=false;
        const bool started=realSelected()?drive_->startReal(realLocation()):drive_->start();
        if(!started) {workflowStatus_=drive_->lastError();noticeTimer_.stop();updateNotice();}
        else if(!city_&&autoTilt_&&gpuOn_){follow_.resetZoom();setCity(true);} // glides from the current view
        else if(city_){vehicle_.reset();vehicleAt_.reset();updateVehicle();follow_.resetZoom();startFollow();}
        else fitResults();
        updateNavigationControls();schedule();
    }
    void stopNavigation() {
        drive_->stop();spokenTimer_.stop();spoken_.clear();updateNavigationControls();refreshToast();
        if(stage()==Stage::Route) fitResults(); // back to the route overview
        schedule();
    }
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
        reveal(recenter_,!bare_&&city_&&drive_&&drive_->active()&&!drive_->arrived()&&!following_);canvas_->setProperty("navigationFollowing",following_);
        if(!recenter_->isHidden()) reveal(road_,false);
        placeOverlays();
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
    void updateNavigationControls() {
        const bool active=drive_->active();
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
        const bool arrived=drive_->arrived();
        canvas_->setProperty("navigationRealLocation",active?drive_->real()||(arrived&&realSelected()):realSelected());
        if(const auto status=drive_->sourceStatus()) canvas_->setProperty("locationStatus",int(*status));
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
        refreshPanels();
    }
    void sync() {
        // A map was opened, replaced or closed (its dataset deleted).
        if(map_!=flow_->map()) {
            map_=flow_->map();labels_.clear();destination_.reset();departure_.reset();mine_.reset();myStart_.reset();choices_={};compareCancel_->store(true);pyramidBase_={};regionStatus_.clear();
            if(map_) {
                pyramid_.setSource([map=map_](const QString& root,double density){return map->openTiles(root,density);});
                buildings_.setSource(map_->openBuildings(pyramid_.cacheRoot()));
                closeSearch();applyCapabilities();fit();
            } else {
                navigateAfterPlan_=false;
                if(drive_->active()) drive_->stop();
                pyramid_.clearDataset();buildings_.clear();++pyramidRevision_;regionTimer_.stop();closeSearch();applyCapabilities();
            }
        }
        updateNavigationControls();
        if(!flow_->busy()&&stage()==Stage::Route) {
            const bool fresh=!choices_[choiceOf(flow_->state().routeMode)].ready;compareRoutes();
            if(fresh&&!navigateAfterPlan_) {refreshPanels();fitResults();}
        }
        if(navigateAfterPlan_&&!flow_->busy()) {
            navigateAfterPlan_=false;
            if(flow_->lastResult().ok&&routeReady()) startNavigation();
        }
        cancel_->setEnabled(flow_->busy());updateTrackActions();
        canvas_->setProperty("trackPointCount",int(flow_->trackPoints().size()));
        if(lastStatus_!=flow_->status()) {
            lastStatus_=flow_->status();workflowStatus_=lastStatus_;noticeTimer_.stop();if(quiet_||drive_->active()) quietStatus_=lastStatus_; // driving: the guidance card shows the state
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
    void closeResults() {
        searchDelay_.stop();if(poiSearch_) poiCancel_->store(true);
        resultsOpen_=false;searched_.clear();pois_.clear();selectedPoi_=-1;canvas_->setProperty("poiCount",0);refreshPanels();schedule();
    }
    void closeSearch() {search_->input->clear();closeResults();}
    // While typing only the list changes; Enter also brings every result into view.
    void searchPois(bool showOnMap) {
        const auto text=search_->input->text().trimmed();const auto map=map_;
        if(text.isEmpty()) return;
        if(!map||!map->info().places) {workflowStatus_=map?map->info().limitation:QStringLiteral("请先打开地图");updateNotice();return;}
        if(poiSearch_) poiCancel_->store(true);
        auto token=std::make_shared<std::atomic_bool>(false);poiCancel_=token;
        const auto from=origin();
        if(showOnMap) {workflowStatus_=QString("正在搜索“%1”…").arg(text);updateNotice();}
        auto* watcher=new QFutureWatcher<std::pair<QVector<data::PoiHit>,QString>>(this);poiSearch_=watcher;
        connect(watcher,&QFutureWatcher<std::pair<QVector<data::PoiHit>,QString>>::finished,this,[this,watcher,token,text,from,showOnMap]{
            const auto [hits,error]=watcher->result();watcher->deleteLater();if(poiSearch_==watcher) poiSearch_=nullptr;
            if(token->load()) return;
            if(!error.isEmpty()) {workflowStatus_="兴趣点搜索失败："+error;updateNotice();return;}
            pois_=hits;selectedPoi_=-1;searched_=text;resultsOpen_=true;canvas_->setProperty("poiCount",int(hits.size()));
            auto* list=results_->list;list->clear();
            for(const auto& hit:hits) {
                auto* item=new QListWidgetItem(hit.poi.name+QLatin1Char('\n')+placeAddress(hit.poi),list);
                item->setData(RowDelegate::kIconRole,placeIcon(hit.poi.category,hit.poi.kind));item->setData(RowDelegate::kMetaRole,distanceText(hit.distanceM));
            }
            results_->setSummary(from.second==Origin::Mine?QStringLiteral("按离我的位置远近"):from.second==Origin::Start?QStringLiteral("按离起点远近"):QStringLiteral("按离地图中心远近"),
                hits.isEmpty()?QStringLiteral("没有找到名称包含“%1”的地点").arg(text):QString());
            if(showOnMap||workflowStatus_.startsWith(QStringLiteral("兴趣点搜索失败"))) {
                workflowStatus_=hits.isEmpty()?QString("没有找到名称包含“%1”的兴趣点").arg(text)
                    :hits.size()>=20?QString("“%1”：显示最近的 20 个兴趣点").arg(text):QString("“%1”：找到 %2 个兴趣点").arg(text).arg(hits.size());
                quietStatus_=workflowStatus_;noticeTimer_.start();updateNotice();
            }
            refreshPanels();if(showOnMap&&!hits.isEmpty()) showAll(from.first);
            schedule();emit poiResultsReady();
        });
        watcher->setFuture(QtConcurrent::run([map,text,origin=from.first,token]()->std::pair<QVector<data::PoiHit>,QString>{
            try{return {map->searchPlaces(text,origin,20,token),{}};}
            catch(const std::exception& e){return {{},QString::fromUtf8(e.what())};}}));
    }
    // Keeps the start and every result on screen when some are outside.
    void showAll(QPointF origin) {
        const auto actual=aspectView(view_,canvas_->size());const auto inner=actual.adjusted(actual.width()*.05,actual.height()*.05,-actual.width()*.05,-actual.height()*.05);
        QRectF box(mapProject(origin),QSizeF());bool outside=false;
        for(const auto& hit:pois_){const auto p=mapProject({hit.poi.longitude,hit.poi.latitude});box=box.united(QRectF(p,QSizeF()));if(!inner.contains(p))outside=true;}
        if(!outside) return;
        flyTo(framed(box,.15,results_->visible().right()));
    }
    void selectPoi(int i) {
        if(i<0||i>=pois_.size()) return;
        canvas_->setProperty("selectedPoi",i);const auto poi=pois_[i].poi;
        choosePlace({poi.longitude,poi.latitude},poi.name,placeAddress(poi));
    }
    void showPoiMenu(int i) {
        auto* menu=new QMenu(canvas_);menu->setObjectName("poiMenu");menu->setAttribute(Qt::WA_DeleteOnClose);
        auto* go=menu->addAction("到这去");go->setObjectName("poiGoHere");
        const QPointF target(pois_[i].poi.longitude,pois_[i].poi.latitude);const auto name=pois_[i].poi.name;
        const auto address=placeAddress(pois_[i].poi);
        connect(go,&QAction::triggered,this,[this,target,name,address]{choosePlace(target,name,address,false);if(flow_->startPoint()) plan();});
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
        flyTimer_.stop();if(following_){follow_.zoom(factor);return;}
        const auto center=view_.center();
        const double width=std::clamp(view_.width()*factor,50.,100000.);const double height=width*view_.height()/view_.width();
        view_=QRectF(center-QPointF(width/2,height/2),QSizeF(width,height));clampView();schedule();regionTimer_.start();
    }
    void fit() {
        if(!map_) return;
        stopFollow();flyTimer_.stop();
        const auto bounds=map_->info().initialView;
        view_=QRectF(mapProject({bounds.minLon,bounds.minLat}),mapProject({bounds.maxLon,bounds.maxLat})).normalized();
        if(view_.width()<100) view_.adjust(-50,0,50,0);
        if(view_.height()<100) view_.adjust(0,-50,0,50);
        view_.adjust(-view_.width()*.05,-view_.height()*.05,view_.width()*.05,view_.height()*.05);
        clampView();schedule();regionTimer_.start();
    }
    // The view that shows a box in the part of the canvas right of `left` pixels.
    QRectF framed(QRectF box,double margin,int left) const {
        const double W=canvas_->width(),H=canvas_->height();
        // Beside the panel there is room for the tools on the right and the scale below.
        const QRectF room=W-left>420&&H>300?QRectF(left+40,70,W-left-150,H-140):QRectF(0,0,W,H);
        const double pad=std::max(80.,std::max(box.width(),box.height())*margin);box.adjust(-pad,-pad,pad,pad);
        const double scale=std::max(box.width()/room.width(),box.height()/room.height()); // world metres per pixel
        const QPointF centre=box.center()+QPointF(W/2-room.center().x(),room.center().y()-H/2)*scale;
        return {centre-QPointF(W,H)*scale/2,QSizeF(W,H)*scale};
    }
    void fitResults() {
        if(!map_) return;
        QVector<QPointF> points=flow_->state().route;points+=flow_->state().matched;points+=flow_->trackPoints();
        if(stage()==Stage::Route) for(const auto& group:routeGroups()) points+=choices_[group.front()].result.route;
        if(points.isEmpty()) return;
        const auto first=mapProject(points.front());double left=first.x(),right=left,top=first.y(),bottom=top;
        for(const auto& geo:points) {const auto p=mapProject(geo);left=std::min(left,p.x());right=std::max(right,p.x());top=std::min(top,p.y());bottom=std::max(bottom,p.y());}
        fitted_=true;fitTarget_=framed(QRectF(QPointF(left,top),QPointF(right,bottom)),.06,leftEdge());flyTo(fitTarget_);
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
    // Maps on this computer, then the pages for online maps and for downloads.
    void showDatasets(const QVector<app::ImportResult>& entries) {
        datasets_->clear();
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
        if(!entries.isEmpty()) datasets_->addSeparator();
        for(const auto& [text,name,page]:{std::tuple{"在线地图…","mapOnlinePage","online"},std::tuple{"离线地图…","mapOfflinePage","offline"}}) {
            auto* action=datasets_->addAction(QString::fromUtf8(text));action->setObjectName(name);
            connect(action,&QAction::triggered,this,[this,page=page]{emit pageRequested(page);});
        }
    }
    void refreshDatasets() {
        if(catalog_) return;
        auto* watcher=new QFutureWatcher<QVector<app::ImportResult>>(this);catalog_=watcher;
        connect(watcher,&QFutureWatcher<QVector<app::ImportResult>>::finished,this,[this,watcher] {
            const auto entries=watcher->result();catalog_=nullptr;watcher->deleteLater();showDatasets(entries);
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
        updateTilt();
        if(followTimer_.isActive()&&canvas_->isVisible()&&pose_){stale_=true;return;} // the next step draws it
        showView();if(!debounce_.isActive()) debounce_.start();
    }
    void showView() {
        ++revision_;updateDragHandle();const auto view=camera();compass_->setBearing(view.bearing);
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
        c.state=state;c.map=map_;c.dark=theme_.isDark();c.colors=mapColors(c.dark);c.ui=theme_.colors();c.start=flow_->startPoint();c.end=flow_->endPoint();
        c.navigation=drive_->snapshot();c.truth=drive_->truePosition();c.realGps=drive_->real();c.mine=mine_;
        c.startIsMine=startIsMine();c.showGps=gpsAction_->isChecked();c.covered=coveredAreas();c.surfaces=surfaces_;
        if(adjusting_) c.picking=focus();
        if(stage()==Stage::Place&&!adjusting_&&destination_) c.endName=destination_->name;
        if(stage()==Stage::Route) {
            const int shown=choiceOf(state.routeMode);const auto groups=routeGroups();
            const auto label=[](const Choice& choice){return minutesText(secondsOf(choice))+QLatin1Char('|')+distanceText(choice.result.distanceM);};
            c.routeColour=routeColour(c.colors,shown);
            for(const auto& group:groups) {
                const auto& choice=choices_[group.front()];const auto colour=routeColour(c.colors,group.front());
                if(group.contains(shown)) {c.routeColour=colour;c.routeLabel=label(choice);} else c.others.append({choice.result.route,colour,label(choice)});
            }
        }
        canvas_->setProperty("startIsMyLocation",c.startIsMine);
        for(const auto& hit:pois_)c.pois.append({QPointF(hit.poi.longitude,hit.poi.latitude),hit.poi.name});
        c.selectedPoi=selectedPoi_;c.track=flow_->trackPoints();
        if(followTimer_.isActive()&&pose_){c.vehicle=pose_;c.driven=pose_->onRoute;}
        if(!c.driven&&c.navigation&&c.navigation->currentPosition&&c.navigation->remainingDistanceM){
            const auto& at=c.navigation->currentPosition->coordinate;
            c.driven=splitRoute(state.route,{at.longitudeDeg,at.latitudeDeg},*c.navigation->remainingDistanceM);}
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
        if(canvas_->live()) {
            // Painted by the OpenGL layer whenever the view or the content changes.
            std::optional<QPointF> marker;const auto markers=sceneMarkers(c,camera,marker).size();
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
            if(revision==revision_&&!canvas_->live()) {
                if(result.render.error.isEmpty()) {
                    canvas_->setFrame(result.render.frame,view);cache_=result.render.baseCache;key_=result.render.baseCacheKey;tile_=result.tile;tileKey_=result.tileKey;
                    published(result.render.stats.markerCount);
                    canvas_->setProperty("cacheHit",result.render.stats.cacheHit);canvas_->setProperty("renderElapsedMs",result.totalMs);
                    canvas_->setProperty("renderFrameBytes",qulonglong(result.render.stats.frameBytes));
                    canvas_->setProperty("renderBaseCacheBytes",qulonglong(result.render.stats.baseCacheBytes));
                    emit framePublished();
                } else {workflowStatus_=result.render.error;updateNotice();}
            }
            if(pending_||revision!=revision_) {pending_=false;debounce_.start();}
        });
        watcher->setFuture(QtConcurrent::run([content,roadsRevision,view,size,image,key,tile,tileKey,pyramidBase,pyramidView] {
            return drawFrame(*content,roadsRevision,view,size,image,key,tile,tileKey,pyramidBase,pyramidView);
        }));
    }
    // GPU switch in the map menu. Without a GPU it stays off and disabled; with
    // one it starts on unless the saved preference says otherwise.
    void setupGpu() {
        const auto& gpu=renderer::gpuInfo();
        gpuAction_->setText(gpu.available?QStringLiteral("GPU 渲染"):QStringLiteral("GPU 渲染（%1）").arg(gpu.reason));
        gpuAction_->setEnabled(gpu.available);gpuAction_->setToolTip(gpu.renderer);
        canvas_->setProperty("gpuAvailable",gpu.available);canvas_->setProperty("openGlAvailable",gpu.openGl);canvas_->setProperty("gpuRenderer",gpu.renderer);
        // Also created when the switch is saved as off, see MapGlLayer.
        if(gpu.available) canvas_->createGpuLayer();
        applyGpu(gpu.available);
    }
    void applyGpu(bool on) {
        gpuOn_=on&&renderer::gpuInfo().available;
        if(!gpuOn_) setCity(false,true);
        gpuAction_->setChecked(gpuOn_);updateLive();applyCapabilities();
    }
    Theme& theme_;bool baseDark_=theme_.isDark();app::NavigationWorkflow* flow_;QString directory_;
    MapCanvas* canvas_;bool navigateAfterPlan_=false,replanWhenReady_=false;QMenu *menu_,*datasets_;QAction *gpuAction_=nullptr,*onlyMap_,*cancel_,*exportTrack_=nullptr,*matchTrack_=nullptr,*clearTrack_=nullptr;
    static constexpr double kMinTilt=20,kStartTilt=54; // degrees; the flat map is the untilted view
    static constexpr double kLevelSlack=.1;            // keeps the view from changing back and forth at the limit
    bool gpuOn_=false,emulationNoted_=false;            // the GPU switch; the slow-3D notice was shown
    bool city_=false,tilted_=false;                    // chosen layer; whether it is shown tilted at this scale
    double pitch_=0,bearing_=0,cityPitch_=kStartTilt,cityBearing_=0; // of the view; to return to when close again
    QTimer tiltTimer_;double tiltFrom_=0,turnFrom_=0,tiltStart_=0;
    QMenu *layerMenu_=nullptr,*algorithmMenu_=nullptr;QAction *flatLayer_=nullptr,*cityLayer_=nullptr;QAction* gpsAction_=nullptr;IconButton* layerButton_=nullptr;
    BuildingStore buildings_;QString buildingStatus_;
    // 3D navigation.
    VehicleTrack vehicle_;FollowCamera follow_;std::optional<VehiclePose> pose_;std::optional<QPointF> vehicleAt_;QElapsedTimer clock_;
    QTimer followTimer_,labelTimer_;bool following_=false,stale_=false,autoTilt_=true,closeUp_=true;double followPitch_=kStartTilt,followTilt_=kStartTilt,steppedAt_=0,coveredScale_=1,loadedAt_=-1e9;QRectF covered_;
    SceneLabels labels_;
    TilePyramid pyramid_;QImage pyramidBase_;QRectF pyramidView_;quint64 pyramidRevision_=0;bool pyramidComplete_=false;
    std::shared_ptr<const app::MapDataSource> map_; // the open map; empty before one is chosen
    QRectF view_;QTimer debounce_,regionTimer_,noticeTimer_;
    quint64 revision_=0;bool pending_=false;
    QFutureWatcher<Prepared>* watcher_=nullptr;QFutureWatcher<QVector<app::ImportResult>>* catalog_=nullptr;
    QImage cache_,tile_;QString key_,tileKey_,regionStatus_,workflowStatus_,lastStatus_;
    bool voiceListening_=false,locateAsStart_=false,planAfterLocate_=false;
    // Panels over the map, children of the canvas; the trip bar sits below it.
    BrandChip* brand_=nullptr;SearchBox* search_=nullptr;ResultsPanel* results_=nullptr;PlaceCard* place_=nullptr;RoutePanel* routes_=nullptr;
    GuidanceCard* guide_=nullptr;SpeedCard* speed_=nullptr;LanePanel* lanes_=nullptr;RoadChip* road_=nullptr;Toast* toast_=nullptr;ConfirmBar* confirm_=nullptr;EmptyMapCard* empty_=nullptr;
    CompassButton* compass_=nullptr;ToolPanel *layersPanel_=nullptr,*zoomPanel_=nullptr,*locatePanel_=nullptr;ActionButton* recenter_=nullptr;TripBar* trip_=nullptr;
    bool resultsOpen_=false,adjusting_=false,bare_=false,restoring_=false,announced_=false,quiet_=false,slowLoading_=false,fitted_=false;
    QString searched_,spoken_,voiceStatus_,quietStatus_,shownToast_;QRectF fitTarget_;QTimer searchDelay_,spokenTimer_,toastDelay_;
    std::optional<NamedPlace> destination_,departure_;QVector<QPointF> favorites_;double multiplier_=1;
    Choices choices_;QFutureWatcher<Choices>* compare_=nullptr;std::shared_ptr<std::atomic_bool> compareCancel_=std::make_shared<std::atomic_bool>(false);
    QVector<RoadSurface> surfaces_;
    QTimer flyTimer_;QRectF flyFrom_,flyTarget_;double flyStart_=0;
    QVector<data::PoiHit> pois_;int selectedPoi_=-1;
    QFutureWatcher<std::pair<QVector<data::PoiHit>,QString>>* poiSearch_=nullptr;std::shared_ptr<std::atomic_bool> poiCancel_=std::make_shared<std::atomic_bool>(false);
    SimulatedDrive* drive_=nullptr;
    contracts::LocationSource* realLocation_=nullptr;
    IconButton* locate_=nullptr;app::CurrentLocation* locator_=nullptr;std::optional<UserFix> mine_;
    std::optional<QPointF> myStart_;  // start point set by 定位到我的位置 (drawn as the blue position icon)
};
}
QWidget* createMapPage(Theme& theme,app::NavigationWorkflow* flow,const QString& cache,QWidget* parent) {
    return new MapPage(theme,flow,cache,parent);
}
}
#include "MapView.moc"
