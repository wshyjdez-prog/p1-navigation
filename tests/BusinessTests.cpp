#include "app/BatchMatching.h"
#include "app/MainWindow.h"
#include "app/ImportPage.h"
#include "app/NavigationWorkflow.h"
#include "app/OsmxImportAdapter.h"
#include "app/RoutingProfile.h"
#include "app/user/UserDataService.h"
#include "ui/map/SimulatedDrive.h"
#ifdef P1_VOICE_AVAILABLE
#include "app/voice/VoiceNavigationBridge.h"
#include "app/voice/VoiceService.h"
#endif
#include "data/import/PoiSearch.h"
#include <QLineEdit>
#include <QListWidget>
#include <QOpenGLWidget>
#include <QComboBox>
#include "SmallOsm.h"
#include "data/import/Sqlite.h"
#include "data/import/OsmImportParser.h"
#include "contracts/ImportedDataset.h"
#include "data/osmx/OsmxStore.h"
#include "algorithms/core/BoostAStar.h"
#include "ui/common/Theme.h"
#include "ui/map/TilePyramid.h"
#include <QtTest>
#include <QDataStream>
#include <QDirIterator>
#include <QTemporaryDir>
#include <QFile>
#include <random>
#include <QLabel>
#include <QPushButton>
#include <QTabWidget>
#include <QDoubleSpinBox>
#include <QTimer>
#include <QElapsedTimer>
#include <QSet>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QXmlStreamWriter>
#include <QAction>
#include <QContextMenuEvent>
#include <QMenu>
using namespace p1;
namespace {
QByteArray fixture(){return R"(<osm version="0.6">
<node id="1" lat="30.593" lon="114.305"/><node id="2" lat="30.593" lon="114.306"/>
<node id="3" lat="30.593" lon="114.307"/><node id="4" lat="30.594" lon="114.305"/><node id="5" lat="30.594" lon="114.306"/>
<node id="6" lat="31.5" lon="115.5"/><node id="7" lat="31.501" lon="115.501"/>
<way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/><tag k="highway" v="residential"/><tag k="oneway" v="yes"/><tag k="name:zh" v="真实数据测试路"/></way>
<way id="11"><nd ref="4"/><nd ref="5"/><tag k="highway" v="residential"/></way>
<way id="12"><nd ref="6"/><nd ref="7"/><tag k="highway" v="primary"/></way></osm>)";}
void write(const QString& path,const QByteArray& b){QFile f(path);if(!f.open(QIODevice::WriteOnly)||f.write(b)!=b.size())throw std::runtime_error("fixture write failed");}
QPoint mapPixel(QWidget* canvas,const app::RoadNetwork& projection,QPointF point) {
    Q_UNUSED(projection);
    const auto center=ui::mapProject({canvas->property("centerLongitude").toDouble(),canvas->property("centerLatitude").toDouble()});
    const auto p=ui::mapProject(point);
    return {qRound((.5+(p.x()-center.x())/canvas->property("viewWidthMetres").toDouble())*canvas->width()),
            qRound((.5-(p.y()-center.y())/canvas->property("viewHeightMetres").toDouble())*canvas->height())};
}
}
// OSMX v1: three nodes and one residential road.
QByteArray osmxFixture(){
    QByteArray bytes("OSMX");QDataStream out(&bytes,QIODevice::Append);out.setByteOrder(QDataStream::LittleEndian);
    const auto text=[&](QStringView s){out<<quint32(s.size()*2);for(QChar c:s)out<<c.unicode();};
    out<<quint32(1);text({});out<<quint8(1)<<30.5<<114.3<<30.502<<114.3<<quint64(3);
    for(int i=0;i<3;++i)out<<quint64(1001+i)<<30.5+i*.001<<114.3<<quint32(0);
    out<<quint64(1)<<quint64(2001)<<quint32(3)<<quint64(1001)<<quint64(1002)<<quint64(1003)<<quint32(1);text(u"highway");text(u"residential");
    out<<quint64(0);return bytes;
}
class BusinessTests:public QObject{
    Q_OBJECT
    // side x side residential streets, slightly slanted so that no two routes tie.
    QString gridFile(const QString& name,int side){
        QByteArray osm=R"(<osm version="0.6">)";
        for(int r=0;r<side;++r)for(int c=0;c<side;++c)osm+=QString("<node id=\"%1\" lat=\"%2\" lon=\"%3\"/>").arg(r*side+c+1).arg(30.59+r*.0006,0,'f',6).arg(114.30+c*.0007+(r%3)*.0001,0,'f',6).toUtf8();
        for(int r=0;r<side;++r)for(bool row:{false,true}){osm+=QString("<way id=\"%1\">").arg(1000+r*2+row).toUtf8();
            for(int c=0;c<side;++c)osm+=QString("<nd ref=\"%1\"/>").arg(row?r*side+c+1:c*side+r+1).toUtf8();osm+="<tag k=\"highway\" v=\"residential\"/></way>";}
        const auto file=dir_->filePath(name);write(file,osm+"</osm>");return file;
    }
private slots:
    void initTestCase(){QCoreApplication::setOrganizationName("P1Linux");QCoreApplication::setApplicationName("p1-navigation");}
    void init(){dir_=std::make_unique<QTemporaryDir>();source_=dir_->filePath("roads.osm");write(source_,fixture());
        // 用户系统（收藏/历史/偏好）写入每个用例自己的临时库，不碰真实用户数据，也不在用例间残留偏好。
        qputenv("P1_STORAGE_DATA_DIR",dir_->filePath("storage").toUtf8());
        imported_=data::OsmImportParser(dir_->filePath("cache")).parse(source_,{},{},{});QVERIFY2(imported_.ok,qPrintable(imported_.error));}
    void regionalRoads(){data::ImportedDataset cache(imported_.cachePath);auto ds=cache.roads({30.59,114.30,30.60,114.31,true});
        QCOMPARE(ds->wayCount(),quint32(2));QCOMPARE(ds->nodeCount(),quint32(5));QCOMPARE(ds->edges().size(),4);
        QCOMPARE(ds->displayName(*ds->wayIndex(10)),QString("真实数据测试路"));
        auto n=app::NavigationWorkflow::buildNetwork(ds);QCOMPARE(n->graph().edges.size(),size_t(4));
        auto path=algorithms::findRoute(n->graph(),algorithms::model::NodeId(1),algorithms::model::NodeId(3));
        QCOMPARE(path.status,algorithms::RouteStatus::Success);QVERIFY(path.total_distance_m>180&&path.total_distance_m<200);
        QCOMPARE(algorithms::findRoute(n->graph(),algorithms::model::NodeId(3),algorithms::model::NodeId(1)).status,algorithms::RouteStatus::Unreachable);
        // The persistent road model gives the same answer as the exported GraphData.
        const auto modelled=n->model->route(0,2,algorithms::roadmodel::Profile::General);
        QCOMPARE(modelled.status,algorithms::RouteStatus::Success);QVERIFY(std::abs(modelled.total_distance_m-path.total_distance_m)<1e-6);
        QCOMPARE(n->model->route(2,0,algorithms::roadmodel::Profile::General).status,algorithms::RouteStatus::Unreachable);
        auto c=std::make_shared<std::atomic_bool>(true);QVERIFY_EXCEPTION_THROWN(cache.roads({30.59,114.30,30.60,114.31,true},c),std::runtime_error);}
    // Default area of a dataset whose header bounds include the Wuhan demo
    // point but whose roads are elsewhere: the load falls back to the roads.
    void defaultAreaFollowsRoads(){
        const auto file=dir_->filePath("stretched.osm");
        write(file,"<osm version=\"0.6\"><bounds minlat=\"-6.12\" minlon=\"80.62\" maxlat=\"34.97\" maxlon=\"140.67\"/>"
            "<node id=\"1\" lat=\"1.3000\" lon=\"103.8500\"/><node id=\"2\" lat=\"1.3000\" lon=\"103.8510\"/>"
            "<node id=\"3\" lat=\"1.3010\" lon=\"103.8510\"/><node id=\"4\" lat=\"1.3010\" lon=\"103.8500\"/>"
            "<node id=\"5\" lat=\"1.3020\" lon=\"103.8520\"/><node id=\"6\" lat=\"20.0\" lon=\"130.0\"/>"
            "<way id=\"10\"><nd ref=\"1\"/><nd ref=\"2\"/><tag k=\"highway\" v=\"residential\"/></way>"
            "<way id=\"11\"><nd ref=\"2\"/><nd ref=\"3\"/><tag k=\"highway\" v=\"residential\"/></way>"
            "<way id=\"12\"><nd ref=\"3\"/><nd ref=\"4\"/><tag k=\"highway\" v=\"residential\"/></way>"
            "<way id=\"13\"><nd ref=\"3\"/><nd ref=\"5\"/><tag k=\"highway\" v=\"service\"/></way>"
            "<way id=\"14\"><nd ref=\"5\"/><nd ref=\"6\"/><tag k=\"highway\" v=\"trunk\"/></way></osm>");
        const auto entry=data::OsmImportParser(dir_->filePath("stretched-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.loadNearRoads(entry,{QPointF(114.305,30.593)},1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));QVERIFY(flow.state().network);
        const auto area=flow.state().loadedArea;
        QVERIFY2(area.minLat<1.3&&area.maxLat>1.3&&area.minLon<103.85&&area.maxLon>103.85,
                 qPrintable(QString("%1,%2 - %3,%4").arg(area.minLat).arg(area.minLon).arg(area.maxLat).arg(area.maxLon)));
        // An explicit centre keeps the old behaviour: no roads there is an error.
        flow.load(entry,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY(!done.last()[1].toBool());
    }
    void routeAndCancel(){app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY(flow.state().network);
        flow.plan({114.305,30.593},{114.307,30.593});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY(done.last()[1].toBool());QCOMPARE(flow.state().route.size(),3);
        const auto prior=flow.state().route;flow.plan({114.307,30.593},{114.305,30.593});QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,10000);QVERIFY(!done.last()[1].toBool());QCOMPARE(flow.state().route,prior);
        flow.plan({114.305,30.593},{114.305,30.594});QTRY_COMPARE_WITH_TIMEOUT(done.count(),4,10000);QVERIFY(!done.last()[1].toBool());
        flow.load(imported_,30.593,114.305,1);flow.cancel();QTest::qWait(200);QCOMPARE(done.count(),4);QVERIFY(!flow.busy());QCOMPARE(flow.state().route,prior);}
    void uiPipeline(){ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("ui-cache"));window.show();
        auto* import=window.findChild<app::ImportPage*>();auto* flow=window.findChild<app::NavigationWorkflow*>();QVERIFY(flow);
        QSignalSpy done(flow,&app::NavigationWorkflow::completed);int ticks=0;QTimer heartbeat;connect(&heartbeat,&QTimer::timeout,[&]{++ticks;});heartbeat.start(5);
        import->selectFile(source_);import->startImport();QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,15000);QVERIFY2(done[0][1].toBool(),qPrintable(flow->status()));
        QCOMPARE(window.currentPageId(),QString("map"));auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");QTRY_VERIFY_WITH_TIMEOUT(canvas->property("realDataset").toBool(),10000);
        auto* map=window.findChild<QWidget*>("mapPage");QVERIFY(!map->findChild<QDoubleSpinBox*>());
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        auto choose=[&](bool start,QPointF geo) {
            const auto point=mapPixel(canvas,*flow->state().network,geo);
            QContextMenuEvent event(QContextMenuEvent::Mouse,point,canvas->mapToGlobal(point));QApplication::sendEvent(canvas,&event);
            auto* menu=canvas->findChild<QMenu*>("mapPointMenu");if(!menu) return false;
            auto* action=menu->findChild<QAction*>(start?"setMapStart":"setMapEnd");if(!action) return false;
            action->trigger();menu->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);return true;
        };
        QVERIFY(choose(true,{114.305,30.593}));QVERIFY(flow->startPoint());
        QVERIFY(std::abs(flow->startPoint()->x()-114.305)<.00001);
        QVERIFY(choose(false,{114.307,30.593}));QVERIFY(flow->endPoint());
        QTRY_COMPARE_WITH_TIMEOUT(canvas->property("markerCount").toInt(),2,10000);
        QTest::mouseClick(map->findChild<QPushButton*>("calculateRoute"),Qt::LeftButton);QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY(done[1][1].toBool());
        QTRY_COMPARE_WITH_TIMEOUT(canvas->property("routeCount").toInt(),1,10000);
        // Planning shows the whole route beside the panel; a frame of the same view then reuses the base map.
        QTRY_VERIFY(map->findChild<QWidget*>("routePanel")->isVisible());
        bool reused=false;for(int i=0;i<40&&!reused;++i){window.findChild<QAction*>("mapShowGps")->trigger();QTest::qWait(200);
            reused=canvas->property("tilesComplete").toBool()&&canvas->property("cacheHit").toBool();}
        QVERIFY(reused);
        QVERIFY(ticks>2);QVERIFY(window.setCurrentPage("algorithms"));QVERIFY(window.findChild<QLabel*>("algorithmMetrics")->text().contains("耗时"));
        auto* algorithms=window.findChild<QWidget*>("algorithmsPage");algorithms->findChild<QTabWidget*>()->setCurrentIndex(1);
        QTest::mouseClick(algorithms->findChild<QPushButton*>("pickRouteStart"),Qt::LeftButton);QCOMPARE(window.currentPageId(),QString("map"));
        QTest::mouseClick(canvas,Qt::LeftButton,Qt::NoModifier,canvas->rect().center());
        QVERIFY(std::abs(flow->startPoint()->x()-algorithms->findChild<QDoubleSpinBox*>("routeStartLongitude")->value())<.0000001);}
    void automaticMapRegions(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        flow->plan({114.305,30.593},{114.307,30.593});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);
        const auto originalRoute=flow->state().route;const auto originalStart=flow->startPoint();
        const double x=(ui::mapProject({115.5005,31.5005}).x()-ui::mapProject({canvas->property("centerLongitude").toDouble(),canvas->property("centerLatitude").toDouble()}).x())/canvas->property("viewWidthMetres").toDouble();
        const double y=(ui::mapProject({115.5005,31.5005}).y()-ui::mapProject({canvas->property("centerLongitude").toDouble(),canvas->property("centerLatitude").toDouble()}).y())/canvas->property("viewHeightMetres").toDouble();
        const auto revision=canvas->property("regionRevision").toULongLong();
        QVERIFY(QMetaObject::invokeMethod(canvas,"panned",Q_ARG(QPointF,QPointF(x,y))));
        // Progressive frames come first; the newly requested view settles on complete.
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>revision&&canvas->property("tilesComplete").toBool()&&canvas->property("roadCount").toUInt()==1,10000);
        QVERIFY(std::abs(canvas->property("centerLongitude").toDouble()-115.5005)<.00001);
        QCOMPARE(flow->state().route,originalRoute);QVERIFY(flow->startPoint()==originalStart);
        // Planning on roads discovered by browsing loads the endpoints' region.
        flow->plan({115.5,31.5},{115.501,31.501});QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,10000);
        QVERIFY2(done.last()[1].toBool(),qPrintable(flow->status()));
        QVERIFY(flow->state().route.front().x()>115.49);
        const auto after=canvas->property("regionRevision").toULongLong();
        QVERIFY(QMetaObject::invokeMethod(canvas,"panned",Q_ARG(QPointF,QPointF(20,0))));
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>after&&canvas->property("tilesComplete").toBool()&&canvas->property("roadCount").toUInt()==0,10000);
        QVERIFY(canvas->property("tileCount").toInt()>0);
    }
    void clarityMenu(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        auto* high=window.findChild<QAction*>("mapClarityHigh");auto* medium=window.findChild<QAction*>("mapClarityMedium");auto* low=window.findChild<QAction*>("mapClarityLow");
        QVERIFY(high&&medium&&low);QVERIFY(low->isChecked()&&!high->isChecked()&&!medium->isChecked());
        QCOMPARE(window.findChild<QMenu*>("mapClarityMenu")->title(),QString("地图清晰度"));
        const auto zoom=canvas->property("tileZoom").toInt();const auto revision=canvas->property("regionRevision").toULongLong();
        high->trigger();QVERIFY(high->isChecked()&&!low->isChecked());
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>revision&&canvas->property("tilesComplete").toBool(),10000);
        QCOMPARE(canvas->property("tileZoom").toInt(),zoom);
        QDirIterator it(dir_->filePath("cache"),{"*.png"},QDir::Files,QDirIterator::Subdirectories);bool dense=false;
        while(it.hasNext())if(it.next().contains("-d512/"))dense=true;
        QVERIFY(dense);
    }
    // Offscreen has no GPU: the switch stays off and disabled, the CPU draws.
    void drivenRouteIsNotShown(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        flow->setRouteMode(app::RouteMode::Driving); // the general route is drawn in another colour before the drive
        flow->setEndpoint(true,{114.305,30.593});flow->setEndpoint(false,{114.307,30.593});
        flow->plan({114.305,30.593},{114.307,30.593});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY(done.last()[1].toBool());
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* drive=window.findChild<ui::SimulatedDrive*>("simulatedDrive");QVERIFY(canvas&&drive);
        window.findChild<QAction*>("fitNavigationResult")->trigger();
        // Route-blue pixels per metre of view, so that following the vehicle does not matter.
        auto blue=[&]{QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool(),10000);QTest::qWait(400);
            // The map alone, without the panels on it; with a GPU it is in the layer's own framebuffer.
            QImage image(canvas->size(),QImage::Format_RGB32);canvas->render(&image,{},{},QWidget::DrawWindowBackground);
            if(auto* layer=qobject_cast<QOpenGLWidget*>(window.findChild<QWidget*>("mapGlLayer"));layer&&layer->isVisible())image=layer->grabFramebuffer().scaled(canvas->size());
            const auto route=ui::mapColors(theme.isDark()).route;int n=0;
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){const QColor c=image.pixelColor(x,y);
                if(std::abs(c.red()-route.red())+std::abs(c.green()-route.green())+std::abs(c.blue()-route.blue())<12)++n;}
            blue_=n*canvas->property("viewWidthMetres").toDouble();};
        blue();const double whole=blue_;QVERIFY(whole>0);
        drive->setAutoTick(false);drive->setVoiceEnabled(false);QVERIFY(drive->start());
        QTRY_VERIFY_WITH_TIMEOUT(!flow->liveNavigation().preparing,10000);
        for(int i=0;i<12;++i){drive->tick(1000);QTRY_COMPARE_WITH_TIMEOUT(flow->navigationTaskCount(),0,5000);}
        QVERIFY(flow->state().liveTrail&&flow->state().matched.size()>1); // kept for matching...
        blue();QCOMPARE(canvas->property("routeCount").toInt(),1);          // ...but only the route is drawn
        QVERIFY2(blue_<.8*whole&&blue_>.1*whole,qPrintable(QString("%1 of %2").arg(blue_).arg(whole)));
        drive->stop();QTRY_COMPARE_WITH_TIMEOUT(canvas->property("routeCount").toInt(),1,5000);
    }
    void gpuSwitchWithoutGpu(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.show();window.setCurrentPage("map");
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* gpu=window.findChild<QAction*>("mapGpuRendering");QVERIFY(canvas&&gpu);
        if(canvas->property("gpuAvailable").toBool())QSKIP("this device has a GPU");
        QVERIFY(!gpu->isEnabled());QVERIFY(!gpu->isChecked());QVERIFY2(gpu->text().startsWith("GPU 渲染（"),qPrintable(gpu->text()));
        QVERIFY(!window.findChild<QWidget*>("mapGlLayer"));QVERIFY(!canvas->property("gpuActive").toBool());
        // Not even a direct request turns it on, and no preference is written.
        QVERIFY(QMetaObject::invokeMethod(window.findChild<QWidget*>("mapPage"),"setGpuRendering",Q_ARG(bool,true)));
        QVERIFY(!gpu->isChecked());QCOMPARE(window.userData()->preference(app::UserDataService::kScopeNavigation,app::UserDataService::kMapGpu),QString());
    }
    // Needs OpenGL on a display; without a GPU run it with P1_MAP_GPU=software.
    void gpuMatchesCpu(){
        auto differs=[](const QImage& a,const QImage& b){qint64 sum=0,far=0;for(int y=0;y<a.height();++y)for(int x=0;x<a.width();++x){const auto p=a.pixel(x,y),q=b.pixel(x,y);
            const int d=std::max({std::abs(qRed(p)-qRed(q)),std::abs(qGreen(p)-qGreen(q)),std::abs(qBlue(p)-qBlue(q))});sum+=d;far+=d>60;}
            const double n=double(a.width())*a.height();return std::make_pair(sum/n,far/n*100);};
        {
            ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
            auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* gpu=window.findChild<QAction*>("mapGpuRendering");
            if(!canvas->property("gpuAvailable").toBool())QSKIP("no GPU (P1_MAP_GPU=software on a display runs it with emulated OpenGL)");
            QVERIFY(gpu->isEnabled());QVERIFY(gpu->isChecked());QVERIFY(canvas->property("gpuActive").toBool()); // on by default
            auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
            flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
            flow->plan({114.305,30.593},{114.307,30.593});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);
            QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool()&&canvas->property("routeCount").toInt()==1,10000);QTest::qWait(500);
            for(bool dark:{false,true}) {
                theme.setDark(dark);QTest::qWait(800);QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool(),10000);QTest::qWait(200);
                const auto onGpu=canvas->grab().toImage().convertToFormat(QImage::Format_RGB32);QVERIFY(canvas->property("gpuFrames").toULongLong()>0);
                gpu->trigger();QVERIFY(!gpu->isChecked());QVERIFY(!canvas->property("gpuActive").toBool());
                QTest::qWait(400);const auto onCpu=canvas->grab().toImage().convertToFormat(QImage::Format_RGB32);
                QCOMPARE(onGpu.size(),onCpu.size());const auto [mean,far]=differs(onGpu,onCpu);
                if(!qEnvironmentVariableIsEmpty("P1_TEST_SHOTS")){onGpu.save(qEnvironmentVariable("P1_TEST_SHOTS")+(dark?"/gpu-dark.png":"/gpu-light.png"));onCpu.save(qEnvironmentVariable("P1_TEST_SHOTS")+(dark?"/cpu-dark.png":"/cpu-light.png"));}
                qInfo("GPU vs CPU: mean difference %.3f of 255, %.3f%% pixels far apart, paint %.2f ms",mean,far,canvas->property("gpuPaintMs").toDouble());
                QVERIFY2(mean<2&&far<1.5,qPrintable(QString("%1 %2").arg(mean).arg(far)));
                gpu->trigger();QVERIFY(gpu->isChecked());
            }
            // The navigation bar and other cards stay above the OpenGL layer.
            const auto siblings=canvas->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);auto* bar=window.findChild<QPushButton*>("navigationStart");QVERIFY(bar&&bar->isVisible());
            QCOMPARE(siblings.first()->objectName(),QString("mapGlLayer"));QVERIFY(siblings.size()>1);
            // Input reaches the canvas through the OpenGL layer.
            const double before=canvas->property("centerLongitude").toDouble();
            QTest::mousePress(canvas,Qt::LeftButton,{},QPoint(600,400));QTest::mouseMove(canvas,QPoint(500,400));QTest::mouseMove(canvas,QPoint(450,400));QTest::mouseRelease(canvas,Qt::LeftButton,{},QPoint(450,400));
            QTRY_VERIFY_WITH_TIMEOUT(canvas->property("centerLongitude").toDouble()>before,3000);
            for(int i=0;i<10;++i){gpu->trigger();QTest::qWait(30);}
            QVERIFY(gpu->isChecked());gpu->trigger();
            QCOMPARE(window.userData()->preference(app::UserDataService::kScopeNavigation,app::UserDataService::kMapGpu),QString("0"));
        }
        // The saved choice survives a restart; turning it on again needs none.
        ui::Theme theme;app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.show();window.setCurrentPage("map");QTest::qWait(200);
        auto* gpu=window.findChild<QAction*>("mapGpuRendering");QVERIFY(gpu->isEnabled()&&!gpu->isChecked());
        gpu->trigger();QTest::qWait(300);QVERIFY(window.findChild<QWidget*>("mapRenderCanvas")->property("gpuFrames").toULongLong()>0);
    }
    // Cross roads at node 2 (from 1 in the south): restriction semantics, the
    // private gate and the whole import -> plan path.
    void drivingObeysTurnRestrictions(){
        auto osm=[](const QByteArray& gate,const QByteArray& relations){return QByteArray(R"(<osm version="0.6">
<node id="1" lat="30.5900" lon="114.3000"/><node id="2" lat="30.5910" lon="114.3000"/><node id="3" lat="30.5920" lon="114.3000"/>
<node id="4" lat="30.5910" lon="114.2990"/><node id="5" lat="30.5910" lon="114.3010"/><node id="6" lat="30.5920" lon="114.2990">GATE</node>
<way id="10"><nd ref="1"/><nd ref="2"/><tag k="highway" v="primary"/></way>
<way id="11"><nd ref="2"/><nd ref="3"/><tag k="highway" v="primary"/></way>
<way id="12"><nd ref="4"/><nd ref="2"/><tag k="highway" v="secondary"/></way>
<way id="13"><nd ref="2"/><nd ref="5"/><tag k="highway" v="secondary"/></way>
<way id="14"><nd ref="3"/><nd ref="6"/><nd ref="4"/><tag k="highway" v="residential"/></way>RELATIONS</osm>)").replace("GATE",gate).replace("RELATIONS",relations);};
        auto relation=[](int id,int to,const QByteArray& tags){return QByteArray(R"(<relation id="RELID"><member type="way" ref="10" role="from"/><member type="node" ref="2" role="via"/>
<member type="way" ref="TOWAY" role="to"/><tag k="type" v="restriction"/>TAGS</relation>)")
            .replace("RELID",QByteArray::number(id)).replace("TOWAY",QByteArray::number(to)).replace("TAGS",tags);};
        int run=0;
        auto edges=[&](const QByteArray& gate,const QByteArray& relations,app::RouteMode mode,QString* note=nullptr){
            const auto file=dir_->filePath(QString("turn%1.osm").arg(++run));write(file,osm(gate,relations));
            const auto entry=data::OsmImportParser(dir_->filePath("turn-cache")).parse(file,{},{},{});if(!entry.ok) return -1;
            app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
            flow.load(entry,30.5910,114.3000,1);if(!QTest::qWaitFor([&]{return done.count()==1;},10000)) return -2;
            flow.setRouteMode(mode);flow.plan({114.3000,30.5900},{114.2990,30.5910});
            if(!QTest::qWaitFor([&]{return done.count()==2;},10000)||!done.last()[1].toBool()) return -3;
            if(note) *note=flow.status();
            return int(flow.state().route.size())-1;};
        using app::RouteMode;
        const QByteArray noLeft="<tag k=\"restriction\" v=\"no_left_turn\"/>";
        QCOMPARE(edges({},{},RouteMode::Driving),2);
        QVERIFY(edges({},relation(70,12,noLeft),RouteMode::Driving)>2);
        QCOMPARE(edges({},relation(70,12,noLeft),RouteMode::General),2);
        QVERIFY(edges({},relation(70,11,"<tag k=\"restriction\" v=\"only_straight_on\"/>"),RouteMode::Driving)>2);
        QCOMPARE(edges({},relation(70,12,noLeft+"<tag k=\"except\" v=\"bus;motorcar\"/>"),RouteMode::Driving),2);
        QCOMPARE(edges({},relation(70,12,"<tag k=\"restriction:hgv\" v=\"no_left_turn\"/>"),RouteMode::Driving),2);
        QCOMPARE(edges({},relation(70,12,"<tag k=\"restriction:conditional\" v=\"no_left_turn @ (Mo-Fr 07:00-09:00)\"/>"),RouteMode::Driving),2);
        QVERIFY(edges({},relation(70,12,"<tag k=\"restriction:motor_vehicle\" v=\"no_left_turn\"/>"),RouteMode::Driving)>2);
        // Private gate on the detour: turning round at the dead end (5) is legal, so the gate stays shut.
        QString note;
        QVERIFY(edges("<tag k=\"barrier\" v=\"gate\"/><tag k=\"access\" v=\"private\"/>",relation(70,12,noLeft),RouteMode::Driving,&note)>2);
        QVERIFY2(!note.contains("门禁"),qPrintable(note));
    }
    // 1-2-3 is the short way, 1-4-5-3 the detour. access=permit on way 11 (2-3)
    // or node 2 stays open, as in Navit's car profile; a private gate is avoided,
    // and without a detour it is passed with a note.
    void drivingAccessFollowsNavit(){
        int run=0;QString note;
        auto edges=[&](const QByteArray& way,const QByteArray& node,bool detour,app::RouteMode mode){
            const auto file=dir_->filePath(QString("access%1.osm").arg(++run));
            write(file,QByteArray(R"(<osm version="0.6"><node id="1" lat="30.5900" lon="114.3000"/><node id="2" lat="30.5910" lon="114.3000">NODE</node>
<node id="3" lat="30.5920" lon="114.3000"/><node id="4" lat="30.5900" lon="114.3020"/><node id="5" lat="30.5920" lon="114.3020"/>
<way id="10"><nd ref="1"/><nd ref="2"/><tag k="highway" v="primary"/></way>
<way id="11"><nd ref="2"/><nd ref="3"/><tag k="highway" v="primary"/>WAY</way>DETOUR</osm>)").replace("NODE",node).replace("WAY",way)
                .replace("DETOUR",detour?R"(<way id="12"><nd ref="1"/><nd ref="4"/><nd ref="5"/><nd ref="3"/><tag k="highway" v="residential"/></way>)":""));
            const auto entry=data::OsmImportParser(dir_->filePath("access-cache")).parse(file,{},{},{});if(!entry.ok) return -1;
            app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
            flow.load(entry,30.5910,114.3000,1);if(!QTest::qWaitFor([&]{return done.count()==1;},10000)) return -2;
            flow.setRouteMode(mode);flow.plan({114.3000,30.5900},{114.3000,30.5920});
            if(!QTest::qWaitFor([&]{return done.count()==2;},10000)||!done.last()[1].toBool()) return -3;
            note=flow.status();return int(flow.state().route.size())-1;};
        using app::RouteMode;
        const QByteArray permit="<tag k=\"access\" v=\"permit\"/>";
        QCOMPARE(edges({},{},true,RouteMode::Driving),2);
        QCOMPARE(edges(permit,{},true,RouteMode::Driving),2);QVERIFY(!note.contains("门禁"));
        QCOMPARE(edges({},"<tag k=\"barrier\" v=\"gate\"/>"+permit,true,RouteMode::Driving),2);
        QCOMPARE(edges("<tag k=\"motor_vehicle\" v=\"permit\"/>",{},true,RouteMode::Driving),2);
        const QByteArray gate="<tag k=\"barrier\" v=\"gate\"/><tag k=\"access\" v=\"private\"/>";
        QCOMPARE(edges({},gate,true,RouteMode::Driving),3);QVERIFY(!note.contains("门禁"));
        QCOMPARE(edges({},gate,true,RouteMode::General),2);
        QCOMPARE(edges({},gate,false,RouteMode::Driving),2);
        QVERIFY2(note.contains("门禁"),qPrintable(note));
    }
    // Every algorithm on the menu gives the same route in both modes. CH and
    // bidirectional A* are prepared in the background, A* answers meanwhile.
    void routeAlgorithmsSwitchable(){
        const auto file=gridFile("kernel.osm",30);
        const auto entry=data::OsmImportParser(dir_->filePath("kernel-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);int runs=0;
        auto plan=[&]{flow.plan({114.3003,30.5903},{114.3190,30.6060});return QTest::qWaitFor([&]{return done.count()==runs+1;},10000)&&done.at(runs++)[1].toBool();};
        flow.load(entry,30.5985,114.31,2);++runs;QTRY_COMPARE_WITH_TIMEOUT(done.count(),runs,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        using A=app::RouteAlgorithm;using M=app::RouteMode;
        QCOMPARE(flow.routeAlgorithm(),A::ContractionHierarchy);
        QVERIFY(plan());const double length=flow.state().distanceM; // whichever answers
        QTRY_VERIFY_WITH_TIMEOUT(flow.routeKernelReady(),10000);
        QSignalSpy finished(&flow,&app::NavigationWorkflow::routeKernelFinished);
        for(const auto mode:{M::General,M::Driving})for(const auto algorithm:{A::AStar,A::BidirectionalAStar,A::ContractionHierarchy}){
            flow.setRouteMode(mode);finished.clear();flow.setRouteAlgorithm(algorithm);QCOMPARE(flow.routeAlgorithm(),algorithm);
            const auto name=app::routeAlgorithmName(algorithm);
            if(algorithm==A::AStar)QVERIFY(flow.routeKernelReady());
            else{QVERIFY(flow.status().contains(name));QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,10000);QVERIFY(finished[0][0].toBool()&&flow.routeKernelReady());QCOMPARE(flow.status(),name+" 已准备好");}
            QVERIFY(plan());QVERIFY2(flow.status().contains("· "+name+" 路线")&&!flow.status().contains("由 A* 计算"),qPrintable(flow.status()));
            QVERIFY(std::abs(flow.state().distanceM-length)<1e-6);
        }
        flow.load(entry,30.5985,114.31,1);++runs;QTRY_COMPARE_WITH_TIMEOUT(done.count(),runs,10000);
        QTRY_VERIFY_WITH_TIMEOUT(flow.routeKernelReady(),10000); // the new network gets its own
        // Endpoints outside the loaded area: the route brings its own network, and
        // planning the same pair again keeps it, so that its kernel gets used.
        flow.load(entry,30.5985,114.31,.3);++runs;QTRY_COMPARE_WITH_TIMEOUT(done.count(),runs,10000);const auto loaded=flow.state().network;
        QVERIFY(plan());const auto planned=flow.state().network;QVERIFY(planned!=loaded);
        QVERIFY2(flow.status().contains("CH 尚未准备好，本次由 A* 计算"),qPrintable(flow.status()));
        QTRY_VERIFY_WITH_TIMEOUT(flow.routeKernelReady(),10000);
        QVERIFY(plan());QCOMPARE(flow.state().network,planned);QVERIFY2(flow.status().contains("· CH 路线"),qPrintable(flow.status()));
        // Quick changes and removal of the data while preparing.
        for(const auto a:{A::BidirectionalAStar,A::ContractionHierarchy,A::AStar,A::BidirectionalAStar})flow.setRouteAlgorithm(a);
        QTRY_VERIFY_WITH_TIMEOUT(flow.routeKernelReady(),10000);
        flow.setRouteAlgorithm(A::ContractionHierarchy);QVERIFY(flow.unloadDataset(entry.cachePath));QVERIFY(!flow.routeKernelReady());
        for(const auto a:{A::AStar,A::BidirectionalAStar,A::ContractionHierarchy})QCOMPARE(app::routeAlgorithmFromKey(app::routeAlgorithmKey(a)),a);
        QCOMPARE(app::routeAlgorithmFromKey("?"),A::ContractionHierarchy);
    }
    void drivingModeExcludesNonCarRoads(){
        // A--B: footway 96 m; A-E-B: residential with motorcar=no ~100 m;
        // A-C-D-B: residential detour ~318 m. General takes the footway,
        // driving must take the detour (Navit car profile semantics).
        const QByteArray osm=R"(<osm version="0.6">
<node id="1" lat="30.5900" lon="114.3000"/><node id="2" lat="30.5900" lon="114.3010"/>
<node id="5" lat="30.5899" lon="114.3005"/>
<node id="6" lat="30.5910" lon="114.3000"/><node id="7" lat="30.5910" lon="114.3010"/>
<node id="8" lat="30.5920" lon="114.3000"/><node id="9" lat="30.5920" lon="114.3010"/>
<way id="20"><nd ref="1"/><nd ref="2"/><tag k="highway" v="footway"/></way>
<way id="21"><nd ref="1"/><nd ref="5"/><nd ref="2"/><tag k="highway" v="residential"/><tag k="motorcar" v="no"/></way>
<way id="22"><nd ref="1"/><nd ref="6"/><nd ref="7"/><nd ref="2"/><tag k="highway" v="residential"/></way>
<way id="30"><nd ref="6"/><nd ref="8"/><tag k="highway" v="track"/><tag k="tracktype" v="grade5"/></way>
<way id="31"><nd ref="7"/><nd ref="9"/><tag k="highway" v="track"/><tag k="tracktype" v="grade2"/></way>
<way id="32"><nd ref="8"/><nd ref="9"/><tag k="highway" v="pedestrian"/></way>
<way id="33"><nd ref="8"/><nd ref="6"/><tag k="highway" v="living_street"/><tag k="vehicle" v="destination"/></way>
<way id="34"><nd ref="9"/><nd ref="7"/><tag k="highway" v="service"/><tag k="access" v="no"/><tag k="motorcar" v="yes"/></way>
<way id="35"><nd ref="8"/><nd ref="7"/><tag k="highway" v="living_street"/></way>
<way id="36"><nd ref="6"/><nd ref="9"/><tag k="highway" v="steps"/></way></osm>)";
        const auto file=dir_->filePath("driving.osm");write(file,osm);
        const auto entry=data::OsmImportParser(dir_->filePath("driving-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        const auto ds=data::ImportedDataset(entry.cachePath).roads({30.58,114.29,30.60,114.31,true});
        auto allowed=[&](qint64 id){return app::carAllowed(*ds,*ds->wayIndex(id));};
        QVERIFY(!allowed(20));QVERIFY(!allowed(21));QVERIFY(allowed(22));QVERIFY(!allowed(30));QVERIFY(allowed(31));
        QVERIFY(!allowed(32));QVERIFY(!allowed(33));QVERIFY(allowed(35));QVERIFY(!allowed(36));
        // access=no with the more specific motorcar=yes stays open to cars.
        QVERIFY(ds->wayAt(*ds->wayIndex(34)).attributes.isRoutable());QVERIFY(allowed(34));
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(entry,30.5905,114.3005,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        QCOMPARE(flow.routeMode(),app::RouteMode::General);
        flow.plan({114.3000,30.5900},{114.3010,30.5900});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        const double general=flow.state().distanceM;QVERIFY2(general>90&&general<100,qPrintable(QString::number(general)));
        flow.setRouteMode(app::RouteMode::Driving);QCOMPARE(flow.routeMode(),app::RouteMode::Driving);
        flow.plan({114.3000,30.5900},{114.3010,30.5900});QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        const double driving=flow.state().distanceM;QVERIFY2(driving>300&&driving<340,qPrintable(QString::number(driving)));
        QVERIFY(flow.status().contains("行车模式"));
        bool detour=false;for(auto p:flow.state().route)if(std::abs(p.y()-30.5910)<1e-6)detour=true;QVERIFY(detour);
        // An endpoint only on the footway's middle snaps to the nearest car-road node.
        flow.plan({114.30005,30.59},{114.3010,30.5910});QTRY_COMPARE_WITH_TIMEOUT(done.count(),4,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        QCOMPARE(flow.state().route.front(),QPointF(114.3000,30.5900));
    }
    // 1 号：地图“导航”按钮 → 规划并开始模拟导航（真值 → 模拟 GPS → 连续 FMM 导航）；
    // 拖动可把真实位置移到任意处（离开道路模拟偏航），松开时离路线 ≤ 20 m 回到路线行驶。
    // 本用例不依赖 FMM 是否安装；真实 FMM 匹配/重算/到达见 LiveNavigationTests::simulatedDriveMatchesReroutesAndArrives。
    // 1 号（2026-12-03）：右下角“定位到我的位置”。本机 GeoClue2 可能给出位置、被拒或不可用；被拒/不可用时
    // 改用 IP 定位（此处 P1_IP_LOCATION_URL 指向本地 JSON，不联网）。无论哪种，地图都以结果为中心并标出位置。
    void mapLocateMe(){
        {QFile ip(dir_->filePath("ip.json"));QVERIFY(ip.open(QIODevice::WriteOnly));ip.write(R"({"city":"Wuhan","latitude":30.5931,"longitude":114.3062})");}
        qputenv("P1_IP_LOCATION_URL",QUrl::fromLocalFile(dir_->filePath("ip.json")).toString().toUtf8());
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        qunsetenv("P1_IP_LOCATION_URL");
        auto* map=window.findChild<QWidget*>("mapPage");auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");
        auto* locate=map->findChild<QPushButton*>("locateMeButton");QVERIFY(locate);QVERIFY(!locate->isVisible());QTRY_VERIFY(map->findChild<QWidget*>("emptyMapCard")->isVisible());
        QCOMPARE(locate->accessibleName(),QString("定位到我的位置"));
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        // Before any map is loaded: explained, nothing requested.
        QVERIFY(QMetaObject::invokeMethod(locate,"click"));QVERIFY(canvas->property("myLocationError").toString().contains(QStringLiteral("请先导入")));
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        // Bottom-right corner of the map, above the scale bar.
        QTRY_VERIFY(locate->isVisible());QVERIFY(!map->findChild<QWidget*>("emptyMapCard")->isVisible());
        const auto corner=locate->mapTo(map,QPoint(locate->width(),locate->height()));
        QVERIFY(map->width()-corner.x()<=48&&map->height()-corner.y()<=80);
        flow->setEndpoint(false,{114.307,30.593});  // an end point already chosen stays
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        canvas->setProperty("myLocationError",QString());
        QTest::mouseClick(locate,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(!canvas->property("myLocationMethod").toString().isEmpty()||!canvas->property("myLocationError").toString().isEmpty(),20000);
        const auto method=canvas->property("myLocationMethod").toString();
        qInfo().noquote()<<"locate me on this machine:"<<method<<canvas->property("myLocationProvider").toString()<<canvas->property("myLocationError").toString();
        QVERIFY2(!method.isEmpty(),qPrintable(canvas->property("myLocationError").toString()));
        QVERIFY(locate->isEnabled());
        if(method=="ip"){
            // In the middle of the part of the map that the destination card leaves free.
            const auto* card=map->findChild<QWidget*>("placeCard");QVERIFY(card->isVisible());
            QTRY_VERIFY_WITH_TIMEOUT((mapPixel(canvas,*flow->state().network,{114.3062,30.5931})-QPoint((card->geometry().right()+canvas->width())/2,canvas->height()/2)).manhattanLength()<16,5000);
            // IP result = route start (A), no range circle; the view keeps its zoom.
            QVERIFY(flow->startPoint());QVERIFY(std::abs(flow->startPoint()->x()-114.3062)<1e-9&&std::abs(flow->startPoint()->y()-30.5931)<1e-9);
            QVERIFY(canvas->property("myLocationIsStart").toBool());
            QVERIFY(canvas->property("mapNotice").toString().contains(QStringLiteral("已设为起点")));
            QVERIFY(flow->endPoint());
            // Drawn as the blue position icon instead of “A”; a start picked elsewhere is “A” again.
            QTRY_VERIFY(canvas->property("startIsMyLocation").toBool());
            const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
            if(!captures.isEmpty()){QTest::qWait(800);QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("map-locate-me.png")));}
            flow->setEndpoint(true,{114.305,30.593});QTRY_VERIFY(!canvas->property("startIsMyLocation").toBool());
        }
    }
    // 1 号（2026-12-03）：地图页定位来源选择“真实定位”——使用 4 号 GeoClue2 源；结果取决于本机
    // GeoClue2 服务与授权（关闭定位服务时为“定位权限被拒绝”），但必须在 GeoClue2 启动超时（10 s）内给出明确状态。
    void mapRealLocationSelector(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* map=window.findChild<QWidget*>("mapPage");
        flow->setEndpoint(true,{114.305,30.593});flow->setEndpoint(false,{114.307,30.593});
        flow->plan({114.305,30.593},{114.307,30.593});QTRY_VERIFY_WITH_TIMEOUT(done.count()>=2,10000);QVERIFY(done.last()[1].toBool());
        auto* selector=map->findChild<QComboBox*>("navigationLocationSource");QVERIFY(selector);QCOMPARE(selector->count(),2);
        auto* pause=map->findChild<QPushButton*>("navigationPause");auto* speed=map->findChild<QPushButton*>("navigationSpeed");QVERIFY(pause&&speed);
        auto* source=map->findChild<QLabel*>("navigationSource");auto* state=map->findChild<QLabel*>("navigationState");
        QTRY_VERIFY(selector->isVisible());QCOMPARE(selector->currentText(),QString("模拟定位"));QVERIFY(!pause->isVisible()&&!speed->isVisible());
#ifndef P1_GEOCLUE2_AVAILABLE
        QSKIP("built without Qt6::DBus: only the simulated source is offered");
#else
        selector->setCurrentIndex(1);QCOMPARE(selector->currentText(),QString("真实定位"));
        QTest::mouseClick(map->findChild<QPushButton*>("navigationStart"),Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("navigationActive").toBool(),5000);
        auto* drive=window.findChild<ui::SimulatedDrive*>("simulatedDrive");QVERIFY(drive->real());QVERIFY(!selector->isVisible()); // cannot be changed while driving
        QVERIFY(source->isVisible());QCOMPARE(source->text(),QString("真实定位"));QVERIFY(!pause->isVisible()&&!speed->isVisible()); // a real drive cannot be paused
        QVERIFY(map->findChild<QObject*>("geoclue2Location"));
        // Starting is bounded by the source's 10 s timeout; any outcome must be named in the bar.
        QTRY_VERIFY_WITH_TIMEOUT(drive->sourceStatus()&&*drive->sourceStatus()!=contracts::LocationStatus::Starting,12000);
        qInfo().noquote()<<"GeoClue2 on this machine:"<<state->text()<<"·"<<drive->sourceError();
        QVERIFY(!state->text().isEmpty()&&!state->text().contains(QStringLiteral("正在启动")));
        // Regression (2026-12-03): the adapter dropped every GetClient reply and always timed out.
        QVERIFY2(!drive->sourceError().contains(QStringLiteral("启动超时")),qPrintable(drive->sourceError()));
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
        if(!captures.isEmpty()){QTest::qWait(300);QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("map-real-location.png")));}
        QTest::mouseClick(map->findChild<QPushButton*>("navigationStop"),Qt::LeftButton);
        QVERIFY(!drive->active());QVERIFY(selector->isEnabled()&&selector->isVisible());QVERIFY(source->text()!=QString("真实定位"));
        QCOMPARE(map->findChild<QObject*>("geoclue2Location")->property("objectName").toString(),QString("geoclue2Location"));
#endif
    }
    void mapNavigateGpsAndDrag(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* map=window.findChild<QWidget*>("mapPage");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        // Browse -> destination card -> route panel -> navigation: each step shows only its own panel.
        auto* plan=map->findChild<QPushButton*>("calculateRoute");auto* navigate=map->findChild<QPushButton*>("navigationStart");QVERIFY(plan&&navigate);
        auto* search=map->findChild<QWidget*>("poiSearchBar");auto* trip=map->findChild<QWidget*>("tripBar");QVERIFY(search&&trip);
        QVERIFY(search->isVisible()&&!plan->isVisible()&&!navigate->isVisible()&&!trip->isVisible());
        flow->setEndpoint(true,{114.305,30.593});QVERIFY(!plan->isVisible());
        flow->setEndpoint(false,{114.307,30.593});QTRY_VERIFY(plan->isVisible());QVERIFY(!navigate->isVisible());QVERIFY(flow->state().route.isEmpty());
#ifdef P1_VOICE_AVAILABLE
        // Voice guidance reaches the real voice service (Piper writes a WAV; no sound card needed).
        auto* voice=window.findChild<app::VoiceService*>("voiceService");QVERIFY(voice);
        app::VoiceOptions voiceOptions;voiceOptions.ttsBackend="piper";voiceOptions.asrBackend="none";voiceOptions.outputWavPath=dir_->filePath("guidance.wav");
        voice->setOptions(voiceOptions);
        QSignalSpy spoken(window.findChild<app::VoiceNavigationBridge*>("voiceNavigationBridge"),&app::VoiceNavigationBridge::announcement);
#endif
        QTest::mouseClick(plan,Qt::LeftButton);QTRY_VERIFY_WITH_TIMEOUT(done.count()>=2,10000);QVERIFY2(done[1][1].toBool(),qPrintable(flow->status()));
        QTRY_VERIFY(navigate->isVisible());QVERIFY(!plan->isVisible()&&!search->isVisible());
        QTest::mouseClick(navigate,Qt::LeftButton);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("navigationActive").toBool(),5000);QVERIFY(!navigate->isVisible());
        QVERIFY(trip->isVisible()&&map->findChild<QWidget*>("guidanceCard")->isVisible());
        QVERIFY(!window.findChild<QWidget*>("navigationBar")->isVisible()); // the trip bar takes its place
        QVERIFY(flow->liveNavigation().active);
        // With a GPU navigation opens in 3D; the pixel positions below are those of the flat map.
        window.findChild<QAction*>("mapFlatLayer")->trigger();
        QCOMPARE(map->findChild<QLabel*>("navigationSource")->text(),QString("模拟定位"));
        // The start announcement does not wait for the first map match.
        QVERIFY2(canvas->property("lastAnnouncement").toString().startsWith(QStringLiteral("开始导航，全程")),qPrintable(canvas->property("lastAnnouncement").toString()));
        auto* voiceToggle=map->findChild<QPushButton*>("navigationVoice");QVERIFY(voiceToggle&&voiceToggle->isChecked());QVERIFY(window.findChild<ui::SimulatedDrive*>("simulatedDrive")->voiceEnabled());
#ifdef P1_VOICE_AVAILABLE
        QVERIFY(spoken.count()>=1);QVERIFY(spoken.first().first().toString().startsWith(QStringLiteral("开始导航")));
#endif
        QTest::mouseClick(voiceToggle,Qt::LeftButton);QVERIFY(!voiceToggle->isChecked());
        QVERIFY(!window.findChild<ui::SimulatedDrive*>("simulatedDrive")->voiceEnabled());
        QTest::mouseClick(voiceToggle,Qt::LeftButton);
        QVERIFY(canvas->property("gpsFixCount").toInt()>=1);
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("gpsFixCount").toInt()>=3,6000);
        auto geo=[&](const char* lon,const char* lat){return QPointF(canvas->property(lon).toDouble(),canvas->property(lat).toDouble());};
        auto metres=[](QPointF a,QPointF b){return QLineF(ui::mapProject(a),ui::mapProject(b)).length()*std::cos(a.y()*M_PI/180);};
        // Fixes are generated around the simulated true position, which drives along the route.
        QVERIFY(canvas->property("truthOnRoute").toBool());
        QVERIFY(std::abs(canvas->property("truthLatitude").toDouble()-30.593)<1e-6);
        QVERIFY(metres(geo("truthLongitude","truthLatitude"),geo("gpsLatestLongitude","gpsLatestLatitude"))<100);
        const double startLon=canvas->property("truthLongitude").toDouble();
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("truthLongitude").toDouble()>startLon,3000);
        // Pause: the vehicle stops, GPS keeps reporting (static drift).
        auto* pause=map->findChild<QPushButton*>("navigationPause");QTest::mouseClick(pause,Qt::LeftButton);QVERIFY(canvas->property("navigationPaused").toBool());
        QTest::qWait(150);
        const double stoppedLon=canvas->property("truthLongitude").toDouble();const auto published=canvas->property("gpsPublished").toULongLong();
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("gpsPublished").toULongLong()>published,3000);
        QCOMPARE(canvas->property("truthLongitude").toDouble(),stoppedLon);
        // Drag the vehicle off the road, 55 m north of the route: it goes exactly where the mouse is.
        QTest::qWait(100);
        QVERIFY(canvas->property("dragHandleVisible").toBool());
        const QPoint handle(qRound(canvas->property("dragHandleX").toDouble()),qRound(canvas->property("dragHandleY").toDouble()));
        const auto centre=canvas->property("centerLongitude").toDouble();
        QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,handle);QVERIFY(canvas->property("markerDragging").toBool());
        const QPointF offRoad(114.306,30.5935);const auto off=mapPixel(canvas,*flow->state().network,offRoad);
        QTest::mouseMove(canvas,off);
        QTRY_VERIFY(metres(geo("truthLongitude","truthLatitude"),offRoad)<3);
        QVERIFY(!canvas->property("truthOnRoute").toBool());
        // While dragging, fixes are produced around the dragged position.
        const auto before=canvas->property("gpsPublished").toULongLong();
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("gpsPublished").toULongLong()>before,3000);
        QVERIFY(metres(geo("gpsLatestLongitude","gpsLatestLatitude"),offRoad)<100);
        QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,off);
        QVERIFY(!canvas->property("markerDragging").toBool());
        QCOMPARE(canvas->property("centerLongitude").toDouble(),centre); // the drag did not pan the map
        // Released 55 m from the route without a re-plan: the vehicle waits off the road.
        QVERIFY(!canvas->property("truthOnRoute").toBool());
        QVERIFY(metres(geo("truthLongitude","truthLatitude"),offRoad)<3);
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
        if(!captures.isEmpty()){QTest::qWait(3000);QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("map-navigation-offroute.png")));}
        // Drag it back next to the road (8 m): on release it rejoins the route.
        // The true-position ring is a drag handle too (as is the matched vehicle icon, when FMM runs).
        QTest::mousePress(canvas,Qt::LeftButton,Qt::NoModifier,mapPixel(canvas,*flow->state().network,geo("truthLongitude","truthLatitude")));
        QVERIFY(canvas->property("markerDragging").toBool());
        const auto near=mapPixel(canvas,*flow->state().network,{114.3062,30.59307});
        QTest::mouseMove(canvas,near);QTest::mouseRelease(canvas,Qt::LeftButton,Qt::NoModifier,near);
        QVERIFY(canvas->property("truthOnRoute").toBool());QVERIFY(std::abs(canvas->property("truthLatitude").toDouble()-30.593)<1e-6);
        if(!captures.isEmpty()){QTest::qWait(1500);QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("map-navigation-gps.png")));}
        QTest::mouseClick(map->findChild<QPushButton*>("navigationStop"),Qt::LeftButton);
        QVERIFY(!canvas->property("navigationActive").toBool());QCOMPARE(canvas->property("gpsFixCount").toInt(),0);
        QVERIFY(!flow->liveNavigation().active);
        QVERIFY(!canvas->property("dragHandleVisible").toBool());QTRY_VERIFY(navigate->isVisible());
        QVERIFY(!trip->isVisible()&&window.findChild<QWidget*>("navigationBar")->isVisible());
    }
    // The FMM distance table of a batch match must fit its storage limit on dense networks.
    void batchMatchingPlan(){
        namespace model=algorithms::model;model::GraphData g;constexpr int side=20;constexpr double step=50;
        for(int r=0;r<side;++r)for(int c=0;c<side;++c)g.nodes.push_back({model::NodeId(g.nodes.size()+1),{c*step,r*step}});
        auto link=[&](int a,int b){for(auto [f,t]:{std::pair{a,b},{b,a}}){model::DirectedEdge e;e.id=model::EdgeId(g.edges.size()+1);e.from=g.nodes[f].id;e.to=g.nodes[t].id;
            e.geometry={g.nodes[f].position,g.nodes[t].position};e.length_m=e.cost_m=step;g.edges.push_back(e);}};
        for(int r=0;r<side;++r)for(int c=0;c<side;++c){if(c+1<side)link(r*side+c,r*side+c+1);if(r+1<side)link(r*side+c,(r+1)*side+c);}
        // 400 nodes: the estimate is exact. On a grid the road distance is |dr|+|dc|.
        qint64 rows=0;for(int a=0;a<side*side;++a)for(int b=0;b<side*side;++b)rows+=a!=b&&(std::abs(a/side-b/side)+std::abs(a%side-b%side))*step<=300;
        QCOMPARE(app::estimatedTableBytes(g,300,{}),rows*37);
        std::vector<algorithms::FmmPoint> track;for(int i=0;i<10;++i)track.push_back({20.*i,3});
        const auto whole=app::planBatchMatching(g,track,100,qint64(1)<<30,{});QVERIFY(!whole.nearby);QCOMPARE(whole.ubodtDeltaM,2000);
        const qint64 limit=2500000;const auto small=app::planBatchMatching(g,track,100,limit,{});
        QVERIFY(small.nearby&&small.nearby->nodes.size()<g.nodes.size());QVERIFY(small.ubodtDeltaM<2000);
        QVERIFY(app::estimatedTableBytes(*small.nearby,small.ubodtDeltaM,{})<=limit);
        // Every junction a path within the threshold can use is kept.
        for(const auto& n:g.nodes)if(n.position.x_m<=180+small.ubodtDeltaM/2.&&n.position.y_m<=small.ubodtDeltaM/2.)
            QVERIFY(std::any_of(small.nearby->nodes.begin(),small.nearby->nodes.end(),[&](const auto& k){return k.id==n.id;}));
        QString error;try{app::planBatchMatching(g,{{0,0},{900,900}},100,limit,{});}catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        QVERIFY2(error.contains(QStringLiteral("点距需小于")),qPrintable(error));
        error.clear();try{app::planBatchMatching(g,track,100,1000,{});}catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        QVERIFY2(error.contains(QStringLiteral("分段匹配")),qPrintable(error));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,app::planBatchMatching(g,track,100,limit,std::make_shared<std::atomic_bool>(true)));
    }
    // FMM lookup (batch matching only): environment variable first; a wrong path is reported
    // with what to do. The map-page drive matches in-process and must work without FMM.
    void matchingBackendLookup(){
        const QByteArray previousFmm=qgetenv("P1_FMM_EXECUTABLE"),previousUbodt=qgetenv("P1_UBODT_EXECUTABLE");
        qputenv("P1_FMM_EXECUTABLE",dir_->filePath("missing/fmm").toUtf8());qputenv("P1_UBODT_EXECUTABLE",dir_->filePath("missing/ubodt_gen").toUtf8());
        QCOMPARE(app::NavigationWorkflow::matchingBackend("fmm"),dir_->filePath("missing/fmm"));
        const auto problem=app::NavigationWorkflow::matchingBackendProblem();
        QVERIFY(problem.contains("fmm")&&problem.contains("ubodt_gen")&&problem.contains("P1_FMM_BACKEND_DIR"));
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        flow.plan({114.305,30.593},{114.307,30.593});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY(done.last()[1].toBool());
        ui::SimulatedDrive drive(&flow);drive.setAutoTick(false);drive.setVoiceEnabled(false);
        QVERIFY(drive.start());
        QTRY_VERIFY_WITH_TIMEOUT(!flow.liveNavigation().preparing,10000);
        for(int i=0;i<4;++i){drive.tick(1000);QTRY_COMPARE_WITH_TIMEOUT(flow.navigationTaskCount(),0,5000);}
        QVERIFY2(drive.matchedPosition(),qPrintable(flow.status()+" / "+drive.phase()));
        drive.stop();
        if(previousFmm.isEmpty())qunsetenv("P1_FMM_EXECUTABLE");else qputenv("P1_FMM_EXECUTABLE",previousFmm);
        if(previousUbodt.isEmpty())qunsetenv("P1_UBODT_EXECUTABLE");else qputenv("P1_UBODT_EXECUTABLE",previousUbodt);
#ifdef P1_FMM_BACKEND_DIR_CONFIGURED
        QVERIFY2(app::NavigationWorkflow::matchingBackendProblem().isEmpty(),qPrintable(app::NavigationWorkflow::matchingBackendProblem()));
#endif
    }
    void routeModeMenu(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        QCOMPARE(window.findChild<QMenu*>("mapRouteModeMenu")->title(),QString("路线模式"));
        auto* general=window.findChild<QAction*>("routeModeGeneral");auto* driving=window.findChild<QAction*>("routeModeDriving");QVERIFY(general&&driving);
        QCOMPARE(general->text(),QString("一般模式"));QCOMPARE(driving->text(),QString("行车模式（路程最短）"));
        QVERIFY(general->isChecked()&&!driving->isChecked());
        flow->setEndpoint(true,{114.305,30.593});flow->setEndpoint(false,{114.307,30.593});
        driving->trigger();QVERIFY(driving->isChecked()&&!general->isChecked());QCOMPARE(flow->routeMode(),app::RouteMode::Driving);
        // Switching with both endpoints set re-plans under the new mode.
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow->status()));QVERIFY(flow->status().contains("行车模式"));
        general->trigger();QCOMPARE(flow->routeMode(),app::RouteMode::General);QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,10000);QVERIFY(flow->status().contains("一般模式"));
    }
    // One card per different route; picking a card changes the route and the mode.
    void routeCards(){
        QFile file(dir_->filePath("three-roads.osm"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(test::threeRoads(600));file.close();
        const auto entry=data::OsmImportParser(dir_->filePath("cards-cache")).parse(file.fileName(),{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.resize(1280,800);window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");
        const auto card=[&](const char* name){return window.findChild<QPushButton*>(name);};
        const auto shown=[&]{QStringList names;for(const auto* n:{"routeCardFastest","routeCardFewerSignals","routeCardDriving","routeCardGeneral"})if(card(n)->isVisible())names.append(card(n)->property("routeTitle").toString()+(card(n)->isChecked()?"*":""));return names.join("|");};
        flow->setRouteMode(app::RouteMode::Fastest);
        flow->load(entry,test::kLat,test::kLon,3);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow->status()));
        flow->setEndpoint(true,test::at(0,0));flow->setEndpoint(false,test::at(2000,0));flow->plan(test::at(0,0),test::at(2000,0));
        QTRY_COMPARE_WITH_TIMEOUT(canvas->property("routeChoices").toInt(),4,10000);
        QCOMPARE(shown(),QString("时间最短*|少红绿灯|路程最短")); // the general route is the shortest one here
        QVERIFY2(card("routeCardFastest")->accessibleName().contains("红绿灯 3 个"),qPrintable(card("routeCardFastest")->accessibleName()));
        QVERIFY(card("routeCardFewerSignals")->accessibleName().contains("红绿灯 0 个"));
        QVERIFY(window.findChild<QLabel*>("routeNote")->text().contains("按限速估算"));QVERIFY(!window.findChild<QLabel*>("routeMissing")->isVisible());
        const auto network=flow->state().network;const auto fastest=flow->state().route;
        card("routeCardFewerSignals")->click();
        QCOMPARE(flow->routeMode(),app::RouteMode::FewerSignals);QCOMPARE(flow->state().routeMode,app::RouteMode::FewerSignals);QVERIFY(flow->state().route!=fastest);
        QCOMPARE(flow->state().signalJunctions,0);QCOMPARE(flow->state().network,network); // planned on the same roads
        QVERIFY(window.findChild<QAction*>("routeModeFewerSignals")->isChecked());
        QTRY_COMPARE_WITH_TIMEOUT(shown(),QString("时间最短|少红绿灯*|路程最短"),10000);
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
        if(!captures.isEmpty()){QTest::qWait(900);QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("route-cards.png")));}
        // “行车模式” by voice keeps the kind of driving route that was chosen.
        auto* map=window.findChild<QWidget*>("mapPage");QVERIFY(map);const int planned=done.count();
        QVERIFY(QMetaObject::invokeMethod(map,"applyRouteMode",Q_ARG(bool,true)));QTRY_COMPARE_WITH_TIMEOUT(done.count(),planned+1,10000);QCOMPARE(flow->routeMode(),app::RouteMode::FewerSignals);
        // A map without traffic lights says why a route is missing.
        {data::detail::Db db(entry.cachePath);db.exec("DROP TABLE traffic_signals;");}
        const int before=done.count();flow->load(entry,test::kLat,test::kLon,3);QTRY_COMPARE_WITH_TIMEOUT(done.count(),before+1,10000);
        QVERIFY(!window.findChild<QAction*>("routeModeFewerSignals")->isEnabled());
        flow->setEndpoint(true,test::at(0,0));flow->setEndpoint(false,test::at(2000,0));flow->plan(test::at(0,0),test::at(2000,0));
        QTRY_COMPARE_WITH_TIMEOUT(shown(),QString("时间最短*|路程最短"),10000);
        QVERIFY(window.findChild<QLabel*>("routeMissing")->text().contains("红绿灯数据"));QVERIFY(!card("routeCardFastest")->accessibleName().contains("红绿灯"));
    }
    // Menu "路径规划算法": an existing route is planned again once the algorithm
    // is ready; a running navigation is not interrupted.
    void routeAlgorithmMenu(){
        const auto entry=data::OsmImportParser(dir_->filePath("algorithm-cache")).parse(gridFile("algorithm.osm",12),{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("algorithm-cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* flow=window.workflow();flow->setRouteAlgorithm(app::RouteAlgorithm::ContractionHierarchy);
        QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(entry,30.5933,114.304,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* menu=window.findChild<QMenu*>("mapRouteAlgorithmMenu");QVERIFY(menu);QCOMPARE(menu->title(),QString("路径规划算法"));QCOMPARE(menu->actions().size(),3);
        auto* ch=window.findChild<QAction*>("routeAlgorithmCh");auto* both=window.findChild<QAction*>("routeAlgorithmBidirectional");auto* astar=window.findChild<QAction*>("routeAlgorithmAStar");QVERIFY(ch&&both&&astar);
        both->trigger();QVERIFY(both->isChecked()&&!ch->isChecked());QTRY_VERIFY_WITH_TIMEOUT(flow->routeKernelReady(),10000);QTest::qWait(50);QCOMPARE(done.count(),1); // no route yet
        flow->setEndpoint(true,{114.3003,30.5903});flow->setEndpoint(false,{114.3070,30.5960});QVERIFY(QMetaObject::invokeMethod(window.findChild<QPushButton*>("calculateRoute"),"click"));
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY2(flow->status().contains("· 双向 A* 路线"),qPrintable(flow->status()));const double length=flow->state().distanceM;
        int planned=2;
        for(auto* action:{ch,astar,both,ch}){
            action->trigger();++planned;QTRY_COMPARE_WITH_TIMEOUT(done.count(),planned,10000);QVERIFY(done.last()[1].toBool());
            const auto name=action==ch?"· CH 路线":action==both?"· 双向 A* 路线":"· A* 路线";
            QVERIFY2(flow->status().contains(name),qPrintable(flow->status()));QVERIFY(std::abs(flow->state().distanceM-length)<1e-6);
        }
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
        if(!captures.isEmpty()){
            QVERIFY(QDir().mkpath(captures));QTest::qWait(800);
            for(const bool dark:{false,true}){theme.setDark(dark);QTest::qWait(600);QVERIFY(window.grab().save(QDir(captures).filePath(dark?"route-algorithm-dark.png":"route-algorithm-light.png")));
                auto* main=window.findChild<QMenu*>("mapMainMenu");main->popup({20,20});menu->popup({320,120});QTest::qWait(150);
                QVERIFY(main->grab().save(QDir(captures).filePath(dark?"menu-main-dark.png":"menu-main-light.png")));QVERIFY(menu->grab().save(QDir(captures).filePath(dark?"menu-algorithm-dark.png":"menu-algorithm-light.png")));menu->close();main->close();}
            theme.setDark(false);
        }
        auto* drive=window.findChild<ui::SimulatedDrive*>("simulatedDrive");QVERIFY(drive);drive->setVoiceEnabled(false);QVERIFY(drive->start());
        both->trigger();QTRY_VERIFY_WITH_TIMEOUT(flow->routeKernelReady(),10000);QTest::qWait(100);
        QVERIFY(drive->active());QCOMPARE(done.count(),planned);drive->stop();
        QCOMPARE(window.userData()->preference(app::UserDataService::kScopeNavigation,app::UserDataService::kRouteAlgorithm),QString("bidirectional"));
    }
    void poiSearchGoHere(){
        // Roads of the shared fixture plus 25 POIs "测试超市i" spaced 0.0001° east along 30.5932.
        // POI nodes go before the first way: the importer requires nodes, ways, relations order.
        QByteArray nodes;
        for(int i=0;i<25;++i)nodes+=QString("<node id=\"%1\" lat=\"30.5932\" lon=\"%2\"><tag k=\"shop\" v=\"supermarket\"/><tag k=\"name\" v=\"测试超市%3\"/></node>").arg(900+i).arg(114.305+i*0.0001,0,'f',7).arg(i).toUtf8();
        nodes+="<node id=\"990\" lat=\"30.5935\" lon=\"114.3055\"><tag k=\"amenity\" v=\"cafe\"/><tag k=\"name\" v=\"其他咖啡\"/></node>";
        QByteArray osm=fixture();osm.insert(osm.indexOf("<way"),nodes);
        const auto file=dir_->filePath("poi.osm");write(file,osm);
        const auto entry=data::OsmImportParser(dir_->filePath("poi-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("poi-cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(entry,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* map=window.findChild<QWidget*>("mapPage");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        auto* bar=window.findChild<QWidget*>("poiSearchBar");auto* input=window.findChild<QLineEdit*>("poiSearchInput");auto* list=window.findChild<QListWidget*>("poiResults");
        auto* card=window.findChild<QWidget*>("placeCard");QVERIFY(bar&&input&&list&&card);
        QVERIFY(bar->isVisible()&&!card->isVisible());QVERIFY(bar->mapTo(map,QPoint(0,0)).x()<40&&bar->mapTo(map,QPoint(0,0)).y()<120); // top-left
        QSignalSpy results(map,SIGNAL(poiResultsReady()));
        // Typing searches by itself after a short pause; without a start the map centre counts.
        input->setText("咖啡");QVERIFY(QMetaObject::invokeMethod(input,"textEdited",Q_ARG(QString,input->text())));
        QTRY_COMPARE_WITH_TIMEOUT(results.count(),1,10000);QCOMPARE(list->count(),1);QVERIFY(list->isVisible());QVERIFY(list->item(0)->text().startsWith("其他咖啡"));
        results.clear();const QPointF start(114.305,30.5925);flow->setEndpoint(true,start);
        input->setText("超市");QMetaObject::invokeMethod(input,"returnPressed");
        QTRY_COMPARE_WITH_TIMEOUT(results.count(),1,10000);QCOMPARE(canvas->property("poiCount").toInt(),20);
        QVERIFY(canvas->property("mapNotice").toString().contains("最近的 20"));
        const auto expected=data::searchNearestPoisByScan(entry.cachePath,"超市",start.y(),start.x(),20);QCOMPARE(expected.size(),20);
        QCOMPARE(expected.last().poi.name,QString("测试超市19"));
        QTest::qWait(600); // view fitted to the results; let the frame settle
        const auto target=QPointF(expected.last().poi.longitude,expected.last().poi.latitude);
        const auto at=mapPixel(canvas,*flow->state().network,target);
        {   // The westernmost result lies inside the 800 px offscreen screen: the menu opens beside it.
            const auto west=mapPixel(canvas,*flow->state().network,{expected.first().poi.longitude,expected.first().poi.latitude});
            QVERIFY(canvas->mapToGlobal(west).x()<600);
            QVERIFY(QMetaObject::invokeMethod(canvas,"menuRequested",Q_ARG(QPoint,west)));
            QMenu* first=nullptr;QTRY_VERIFY_WITH_TIMEOUT((first=window.findChild<QMenu*>("poiMenu"))&&first->isVisible(),3000);
            QVERIFY2(QLineF(first->pos(),canvas->mapToGlobal(west)).length()<30,qPrintable(QString("%1,%2").arg(first->pos().x()).arg(first->pos().y())));
            first->close();QTRY_VERIFY_WITH_TIMEOUT(!window.findChild<QMenu*>("poiMenu"),3000);
        }
        QVERIFY(QMetaObject::invokeMethod(canvas,"clicked",Q_ARG(QPointF,QPointF(double(at.x())/canvas->width(),double(at.y())/canvas->height()))));
        // The place becomes the destination and its card opens in place of the list.
        QTRY_VERIFY(card->isVisible());QVERIFY(!list->isVisible());QCOMPARE(window.findChild<QLabel*>("placeName")->text(),QString("测试超市19"));QCOMPARE(*flow->endPoint(),target);
        QVERIFY(window.findChild<QLabel*>("placeDistance")->text().startsWith("距起点"));
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
        if(!captures.isEmpty()){QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("poi-search-info.png")));}
        // Searching again shows the pins once more; the menu of a pin plans a route to it.
        results.clear();input->setText("超市");QMetaObject::invokeMethod(input,"returnPressed");QTRY_COMPARE_WITH_TIMEOUT(results.count(),1,10000);QTest::qWait(600);
        const auto pin=mapPixel(canvas,*flow->state().network,target);
        QVERIFY(QMetaObject::invokeMethod(canvas,"menuRequested",Q_ARG(QPoint,pin)));
        QMenu* menu=nullptr;QTRY_VERIFY_WITH_TIMEOUT((menu=window.findChild<QMenu*>("poiMenu"))&&menu->isVisible(),3000);
        auto* go=menu->findChild<QAction*>("poiGoHere");QVERIFY(go);QCOMPARE(go->text(),QString("到这去"));
        // Opens next to the point. Qt keeps popups on screen, so only check when
        // the point lies well inside the (800 px wide) offscreen test screen.
        if(menu->screen()->geometry().adjusted(0,0,-menu->width(),-menu->height()).contains(canvas->mapToGlobal(pin)))
            QVERIFY(QLineF(menu->pos(),canvas->mapToGlobal(pin)).length()<60);
        go->trigger();menu->close();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow->status()));
        QCOMPARE(*flow->endPoint(),target);QVERIFY(flow->state().route.size()>=2);
        // Dashed connector from the picked start to the snapped road node.
        QCOMPARE(flow->state().route.front(),QPointF(114.305,30.593));
        QTRY_COMPARE_WITH_TIMEOUT(canvas->property("routeCount").toInt(),1,5000);QTest::qWait(300);
        const auto image=canvas->grab().toImage();const auto a=mapPixel(canvas,*flow->state().network,start),b=mapPixel(canvas,*flow->state().network,flow->state().route.front());
        const auto route=ui::mapColors(false).route;int dash=0; // on these streets the general route is also the fastest
        for(int k=20;k<=80;++k){const auto p=QLineF(a,b).pointAt(k/100.).toPoint();const auto c=image.pixelColor(p);
            if(std::abs(c.red()-route.red())+std::abs(c.green()-route.green())+std::abs(c.blue()-route.blue())<90)++dash;}
        QVERIFY2(dash>5&&dash<55,qPrintable(QString::number(dash))); // both inked and gapped: dashed
        if(!captures.isEmpty())QVERIFY(window.grab().save(QDir(captures).filePath("poi-search-route.png")));
        // Back from the route panel to the destination, then clear it with the search text.
        auto* panel=window.findChild<QWidget*>("routePanel");QVERIFY(panel->isVisible()&&!bar->isVisible());
        QVERIFY(QMetaObject::invokeMethod(window.findChild<QWidget*>("routePanelBack"),"click"));
        QVERIFY(!panel->isVisible()&&bar->isVisible()&&card->isVisible());QCOMPARE(*flow->endPoint(),target);
        QVERIFY(QMetaObject::invokeMethod(window.findChild<QWidget*>("poiSearchClose"),"click"));
        QVERIFY(!card->isVisible()&&!flow->endPoint());QVERIFY(input->text().isEmpty());QCOMPARE(canvas->property("poiCount").toInt(),0);
    }
    void planningExpandsAreaWhenRouteLeavesIt(){
        // A and B (~960 m apart) connect only via a detour 3.5 km north: the
        // northern way lies wholly outside the 3 km planning margin (ways that
        // cross the margin are loaded whole). D-E is an isolated road east of B.
        const QByteArray osm=R"(<osm version="0.6">
<node id="1" lat="30.5000" lon="114.3000"/><node id="2" lat="30.5000" lon="114.3100"/>
<node id="3" lat="30.5315" lon="114.3000"/><node id="4" lat="30.5315" lon="114.3100"/>
<node id="5" lat="30.5000" lon="114.3200"/><node id="6" lat="30.5000" lon="114.3220"/>
<way id="1"><nd ref="1"/><nd ref="3"/><tag k="highway" v="residential"/></way>
<way id="2"><nd ref="3"/><nd ref="4"/><tag k="highway" v="residential"/></way>
<way id="3"><nd ref="4"/><nd ref="2"/><tag k="highway" v="residential"/></way>
<way id="4"><nd ref="5"/><nd ref="6"/><tag k="highway" v="residential"/></way></osm>)";
        const auto file=dir_->filePath("detour.osm");write(file,osm);
        const auto entry=data::OsmImportParser(dir_->filePath("detour-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(entry,30.5,114.3,0.2);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        {   // The 3 km margin alone has no path.
            const double dy=3000./111195.08,dx=dy/std::cos(30.5*std::acos(-1.)/180);
            auto ds=data::ImportedDataset(entry.cachePath).roads({30.5-dy,114.30-dx,30.5+dy,114.31+dx,true});auto n=app::NavigationWorkflow::buildNetwork(ds);
            QCOMPARE(n->model->route(*ds->nearestNode(30.5,114.30,10),*ds->nearestNode(30.5,114.31,10),algorithms::roadmodel::Profile::General).status,algorithms::RouteStatus::Unreachable);
        }
        flow.plan({114.30,30.5},{114.31,30.5});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);
        QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        QVERIFY(flow.state().distanceM>7900&&flow.state().distanceM<8100);
        QVERIFY2(flow.status().contains("自动扩大到起终点外 4 km"),qPrintable(flow.status()));
        bool north=false;for(auto p:flow.state().route)if(p.y()>30.531)north=true;QVERIFY(north);
        flow.plan({114.30,30.5},{114.32,30.5});QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,10000);
        QVERIFY(!done.last()[1].toBool());
        QVERIFY2(flow.status().contains("无法规划")&&flow.status().contains("8 km 仍不连通"),qPrintable(flow.status()));
    }
    void planningKeepsFullDetailNearTheSizeLimit(){
        // 0.27° of latitude: over the 0.3° limit with 3 km on both sides, within it with
        // 1 km. Residential roads only, so the tiered network could not connect the ends.
        const QByteArray osm=R"(<osm version="0.6">
<node id="1" lat="30.4000" lon="114.3000"/><node id="2" lat="30.5000" lon="114.3000"/>
<node id="3" lat="30.6000" lon="114.3000"/><node id="4" lat="30.6700" lon="114.3000"/>
<way id="1"><nd ref="1"/><nd ref="2"/><tag k="highway" v="residential"/></way>
<way id="2"><nd ref="2"/><nd ref="3"/><tag k="highway" v="residential"/></way>
<way id="3"><nd ref="3"/><nd ref="4"/><tag k="highway" v="residential"/></way></osm>)";
        const auto file=dir_->filePath("near-limit.osm");write(file,osm);
        const auto entry=data::OsmImportParser(dir_->filePath("near-limit-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(entry,30.5,114.3,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        flow.plan({114.3,30.4},{114.3,30.67});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);
        QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        QVERIFY(!flow.state().tiered);QVERIFY(flow.state().distanceM>29900&&flow.state().distanceM<30200);
    }
    void longRouteUsesTieredNetwork(){
        // 0.7° of longitude (~67 km): over the full-detail limit. A-B link via a
        // motorway; C-D only via residential ways whose middle lies outside every tier.
        const QByteArray osm=R"(<osm version="0.6">
<node id="1" lat="30.5000" lon="114.0000"/><node id="2" lat="30.5000" lon="114.0100"/>
<node id="3" lat="30.5000" lon="114.3500"/><node id="4" lat="30.5000" lon="114.6900"/><node id="5" lat="30.5000" lon="114.7000"/>
<node id="11" lat="30.7000" lon="114.0000"/><node id="12" lat="30.7000" lon="114.0100"/>
<node id="13" lat="30.7000" lon="114.2000"/><node id="14" lat="30.7000" lon="114.5000"/>
<node id="15" lat="30.7000" lon="114.6900"/><node id="16" lat="30.7000" lon="114.7000"/>
<way id="1"><nd ref="1"/><nd ref="2"/><tag k="highway" v="residential"/></way>
<way id="2"><nd ref="2"/><nd ref="3"/><nd ref="4"/><tag k="highway" v="motorway"/><tag k="oneway" v="no"/></way>
<way id="3"><nd ref="4"/><nd ref="5"/><tag k="highway" v="residential"/></way>
<way id="11"><nd ref="11"/><nd ref="12"/><nd ref="13"/><tag k="highway" v="residential"/></way>
<way id="12"><nd ref="13"/><nd ref="14"/><tag k="highway" v="residential"/></way>
<way id="13"><nd ref="14"/><nd ref="15"/><nd ref="16"/><tag k="highway" v="residential"/></way></osm>)";
        const auto file=dir_->filePath("long.osm");write(file,osm);
        const auto entry=data::OsmImportParser(dir_->filePath("long-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        QVERIFY_EXCEPTION_THROWN(data::ImportedDataset(entry.cachePath).roads({30.49,113.99,30.51,114.71,true}),std::invalid_argument);
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(entry,30.5,114.0,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        for(auto mode:{app::RouteMode::General,app::RouteMode::Driving}){
            flow.setRouteMode(mode);const int before=done.count();
            flow.plan({114.0,30.5},{114.7,30.5});QTRY_COMPARE_WITH_TIMEOUT(done.count(),before+1,20000);
            QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));QVERIFY2(flow.status().contains("分级加载"),qPrintable(flow.status()));
            QVERIFY(flow.state().distanceM>66000&&flow.state().distanceM<69000);
        }
        flow.setRouteMode(app::RouteMode::General);const int before=done.count();
        flow.plan({114.0,30.7},{114.7,30.7});QTRY_COMPARE_WITH_TIMEOUT(done.count(),before+1,20000);
        QVERIFY(!done.last()[1].toBool());
        QVERIFY2(flow.status().contains("无法规划")&&flow.status().contains("已尝试分级路网"),qPrintable(flow.status()));
        // Layered query: filtered layers have no area cap; an all-roads layer still does.
        data::ImportedDataset cache(entry.cachePath);
        QCOMPARE(cache.roadsLayered({{{30.4,113.9,30.8,114.8,true},{"motorway"}}})->wayCount(),quint32(1));
        QVERIFY_EXCEPTION_THROWN(cache.roadsLayered({{{30.4,113.9,30.8,114.8,true},{}}}),std::invalid_argument);
    }
    // Opening an OSMX map uses what the import has just parsed; opening a standard OSM area
    // leaves nothing in the shared store.
    void osmxIsParsedOnce(){
        auto& store=data::OsmxStore::shared();store.clear();
        const auto file=dir_->filePath("roads.osmx");write(file,osmxFixture());
        const auto entry=app::OsmxImportAdapter(dir_->filePath("osmx-cache")).parse(file,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
        const auto parsed=store.active();QVERIFY(parsed);
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        const auto open=[&](const app::ImportResult& map,double lat,double lon){done.clear();flow.load(map,lat,lon,1);return QTest::qWaitFor([&]{return done.count()==1;},10000)&&done.last()[1].toBool();};
        QVERIFY2(open(entry,30.501,114.3),qPrintable(flow.status()));QCOMPARE(flow.state().network->roads,parsed);
        // After a restart the file is read once more, under the same ID.
        store.clear();QVERIFY2(open(entry,30.501,114.3),qPrintable(flow.status()));
        const auto again=flow.state().network->roads;QVERIFY(again!=parsed);QCOMPARE(store.find(entry.datasetId),again);
        QVERIFY(open(entry,30.501,114.3));QCOMPARE(flow.state().network->roads,again);
        store.clear();QVERIFY2(open(imported_,30.593,114.305),qPrintable(flow.status()));QVERIFY(!store.active());
    }
    void panZoomKeepsVisibleMapBeforeWorkerReturns(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("cache"));window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* map=window.findChild<QWidget*>("mapPage");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        const auto point=mapPixel(canvas,*flow->state().network,{114.306,30.593});
        const auto center=QPointF(canvas->width()/2.,canvas->height()/2.);
        const auto original=canvas->grab().toImage();QSignalSpy published(map,SIGNAL(framePublished()));
        auto roadVisible=[&](const QImage& image,QPointF p){
            for(int y=qRound(p.y())-2;y<=qRound(p.y())+2;++y)for(int x=qRound(p.x())-2;x<=qRound(p.x())+2;++x)
                if(image.rect().contains(x,y)&&image.pixelColor(x,y)!=ui::mapColors(false).land)return true;
            return false;};
        QVERIFY(roadVisible(original,point));
        QVERIFY(QMetaObject::invokeMethod(canvas,"zoomed",Q_ARG(double,1.25)));
        const auto smaller=canvas->grab().toImage();QCOMPARE(published.count(),0);QVERIFY(smaller!=original);
        QVERIFY(roadVisible(smaller,center+(QPointF(point)-center)/1.25));
        QVERIFY(QMetaObject::invokeMethod(canvas,"zoomed",Q_ARG(double,.8)));
        const auto restored=canvas->grab().toImage();QCOMPARE(published.count(),0);QVERIFY(restored!=smaller);QVERIFY(roadVisible(restored,point));
        QVERIFY(QMetaObject::invokeMethod(canvas,"panned",Q_ARG(QPointF,QPointF(.05,0))));
        const auto moved=canvas->grab().toImage();QCOMPARE(published.count(),0);QVERIFY(moved!=restored);
        QVERIFY(roadVisible(moved,QPointF(point)-QPointF(canvas->width()*.05,0)));
    }
    void trackPointsExportAndMatch(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_->filePath("track-cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* map=window.findChild<QWidget*>("mapPage");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("regionRevision").toULongLong()>1&&canvas->property("tilesComplete").toBool(),10000);
        auto* menu=window.findChild<QMenu*>("mapMainMenu");auto* exportAction=menu->findChild<QAction*>("exportTrackPoints");
        auto* matchAction=menu->findChild<QAction*>("matchTrackPoints");auto* clearAction=menu->findChild<QAction*>("clearTrackPoints");
        QVERIFY(exportAction&&matchAction&&clearAction);QVERIFY(!exportAction->isEnabled()&&!matchAction->isEnabled());
        auto addTrack=[&](QPointF geo){
            const auto point=mapPixel(canvas,*flow->state().network,geo);
            QContextMenuEvent event(QContextMenuEvent::Mouse,point,canvas->mapToGlobal(point));QApplication::sendEvent(canvas,&event);
            auto* popup=canvas->findChild<QMenu*>("mapPointMenu");if(!popup) return false;
            auto* action=popup->findChild<QAction*>("setTrackPoint");if(!action||!action->text().startsWith("设为轨迹点")) return false;
            action->trigger();popup->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);return true;};
        QVERIFY(addTrack({114.3052,30.5931}));QCOMPARE(flow->trackPoints().size(),1);QVERIFY(exportAction->isEnabled()&&!matchAction->isEnabled());
        QVERIFY(addTrack({114.3062,30.5931}));QCOMPARE(flow->trackPoints().size(),2);QVERIFY(matchAction->isEnabled());
        QVERIFY(std::abs(flow->trackPoints()[0].x()-114.3052)<.00001&&std::abs(flow->trackPoints()[1].y()-30.5931)<.00001);
        QTRY_COMPARE_WITH_TIMEOUT(canvas->property("trackPointCount").toInt(),2,10000);
        // Export writes the CSV that "选择轨迹并运行 FMM" reads.
        const auto csv=dir_->filePath("exported-track");map->setProperty("trackExportPath",csv);exportAction->trigger();
        QFile f(csv+".csv");QVERIFY(f.open(QIODevice::ReadOnly));const auto lines=QString::fromUtf8(f.readAll()).split('\n',Qt::SkipEmptyParts);
        QCOMPARE(lines.size(),3);QCOMPARE(lines[0],QString("latitude,longitude"));
        QVERIFY(std::abs(lines[1].split(',')[0].toDouble()-flow->trackPoints()[0].y())<1e-8&&std::abs(lines[2].split(',')[1].toDouble()-flow->trackPoints()[1].x())<1e-8); // 9 decimals
        QVERIFY(canvas->property("mapNotice").toString().contains("已导出 2 个轨迹点"));
        if(const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");!captures.isEmpty()){
            flow->addTrackPoint({114.3058,30.5938});QTRY_COMPARE_WITH_TIMEOUT(canvas->property("trackPointCount").toInt(),3,10000);
            window.findChild<QAction*>("fitNavigationResult")->trigger();QTest::qWait(600);
            QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("track-points-light.png")));
            theme.setDark(true);QTest::qWait(600);QVERIFY(window.grab().save(QDir(captures).filePath("track-points-dark.png")));theme.setDark(false);
            flow->clearTrackPoints();flow->addTrackPoint({114.3052,30.5931});flow->addTrackPoint({114.3062,30.5931});}
        // Matching runs on a worker; without a real backend it fails honestly and keeps the points.
        qputenv("P1_FMM_EXECUTABLE",dir_->filePath("missing-fmm").toUtf8());qputenv("P1_UBODT_EXECUTABLE",dir_->filePath("missing-ubodt").toUtf8());
        matchAction->trigger();QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QCOMPARE(done.last()[0].toString(),QString("FMM 匹配"));
        QVERIFY(!done.last()[1].toBool());QCOMPARE(flow->trackPoints().size(),2);QVERIFY(flow->state().matched.isEmpty());
        // Points outside the loaded 1 km area: the roads around them are loaded first
        // (the error is then about the backend, not about the area).
        flow->clearTrackPoints();QVERIFY(flow->trackPoints().isEmpty()&&!exportAction->isEnabled());
        flow->addTrackPoint({115.5002,31.5002});flow->addTrackPoint({115.5008,31.5008});
        flow->matchTrackPoints();QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,10000);QVERIFY(!done.last()[1].toBool());
        QVERIFY2(!flow->status().contains("区域之外")&&!flow->status().contains("无法加载"),qPrintable(flow->status()));
        qunsetenv("P1_FMM_EXECUTABLE");qunsetenv("P1_UBODT_EXECUTABLE");
        flow->clearTrackPoints();flow->matchTrackPoints();QVERIFY(flow->status().contains("至少需要 2 个轨迹点"));}
    void malformedTrajectory(){app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);flow.load(imported_,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        const auto csv=dir_->filePath("bad.csv");write(csv,"lat,lon\n30.593,114.305\n");flow.match(csv);QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,10000);QVERIFY(!done.last()[1].toBool());QVERIFY(flow.state().matched.isEmpty());}
    void realHubei(){const auto cache=qEnvironmentVariable("P1_REAL_MAP_CACHE");if(cache.isEmpty())QSKIP("Set P1_REAL_MAP_CACHE for real Hubei acceptance");
        const auto imported=data::ImportedDataset(cache).summary();ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme);window.resize(1440,900);window.show();window.setCurrentPage("map");
        auto& flow=*window.findChild<app::NavigationWorkflow*>();QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        int ticks=0;QTimer heartbeat;connect(&heartbeat,&QTimer::timeout,[&]{++ticks;});heartbeat.start(10);
        flow.load(imported,30.593,114.305,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,180000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));qInfo().noquote()<<flow.status()<<flow.metrics();
        auto n=flow.state().network;QVector<quint32> walked;QSet<quint32> seen;quint32 at=0;
        for(quint32 i=0;i<n->roads->nodeCount();++i)if(n->roads->outgoingEdgeCount(i)){at=i;break;}
        walked.append(at);seen.insert(at);
        for(int step=0;step<20;++step){bool next=false;for(quint32 j=0;j<n->roads->outgoingEdgeCount(at);++j){const auto& e=n->roads->edgeAt(n->roads->outgoingEdgeFirst(at)+j);
                if(!seen.contains(e.to)){at=e.to;walked.append(at);seen.insert(at);next=true;break;}}if(!next)break;}
        QVERIFY(walked.size()>=3);const auto& a=n->roads->nodeAt(walked.first());const auto& b=n->roads->nodeAt(walked.last());
        flow.plan({a.lon,a.lat},{b.lon,b.lat});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,30000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));qInfo().noquote()<<flow.status()<<flow.metrics();
        QByteArray csv("latitude,longitude\n");int sample=0;for(auto pt:flow.state().route){if(sample++>=200)break;pt+=QPointF(0.000015,0.000015);
            csv+=QString("%1,%2\n").arg(pt.y(),0,'f',9).arg(pt.x(),0,'f',9).toUtf8();}
        const auto file=dir_->filePath("synthetic-gps-on-real-roads.csv");write(file,csv);flow.match(file);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,240000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));QVERIFY(flow.state().matched.size()>=2);QVERIFY(ticks>20);
        qInfo().noquote()<<"Synthetic GPS on actual Hubei road path; real FMM process:"<<flow.status()<<flow.metrics()<<"GUI heartbeat ticks"<<ticks;
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");QTRY_COMPARE_WITH_TIMEOUT(canvas->property("routeCount").toInt(),3,10000);
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");if(!captures.isEmpty()){
            window.findChild<QAction*>("fitNavigationResult")->trigger();QTest::qWait(400);
            QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath("hubei-route-match-light.png")));
            theme.setDark(true);QTest::qWait(500);QVERIFY(window.grab().save(QDir(captures).filePath("hubei-route-match-dark.png")));
            window.resize(1024,720);QTest::qWait(500);QVERIFY(window.grab().save(QDir(captures).filePath("hubei-compact.png")));
        }
    }
    // Real acceptance (opt-in): dense Singapore roads, where the 2000 m table needs 3 GB.
    void realTrackMatchingSingapore(){const auto cache=qEnvironmentVariable("P1_REAL_MAP_CACHE_SINGAPORE");if(cache.isEmpty())QSKIP("Set P1_REAL_MAP_CACHE_SINGAPORE");
        app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(data::ImportedDataset(cache).summary(),1.2830,103.8500,1.6);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,180000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        flow.setRouteMode(app::RouteMode::Driving);flow.plan({103.8440,1.2790},{103.8560,1.2900});QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,60000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        const auto route=flow.state().route;for(const auto& p:route.mid(0,200))flow.addTrackPoint(p);
        QElapsedTimer t;t.start();flow.matchTrackPoints();QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,120000);
        qInfo().noquote()<<"Singapore batch match"<<t.elapsed()<<"ms ·"<<flow.status();
        QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));QVERIFY(flow.state().matched.size()>=2);
    }
    // Real acceptance (opt-in): track points along a real Hubei A* route with a
    // fixed +-8 m jitter, matched by the real FMM backend (P1_FMM_EXECUTABLE /
    // P1_UBODT_EXECUTABLE). Prints CSV lines "track,..." for the report.
    void realTrackMatching(){const auto cache=qEnvironmentVariable("P1_REAL_MAP_CACHE");if(cache.isEmpty())QSKIP("Set P1_REAL_MAP_CACHE and P1_FMM_* for real track matching");
        const auto imported=data::ImportedDataset(cache).summary();const int repeats=qEnvironmentVariableIntValue("P1_TRACK_REPEATS")>0?qEnvironmentVariableIntValue("P1_TRACK_REPEATS"):3;
        const QPointF origin(114.3200,30.5530);
        auto metric=[](QPointF a,QPointF o){return QPointF((a.x()-o.x())*111195.08*std::cos(o.y()*M_PI/180),(a.y()-o.y())*111195.08);};
        auto distanceToLine=[&](QPointF p,const QVector<QPointF>& line){double best=1e18;const auto o=line.front();const auto q=metric(p,o);
            for(int i=1;i<line.size();++i){const auto a=metric(line[i-1],o),b=metric(line[i],o);const QLineF ab(a,b);const double L2=ab.dx()*ab.dx()+ab.dy()*ab.dy();
                double t=L2>0?((q.x()-a.x())*ab.dx()+(q.y()-a.y())*ab.dy())/L2:0;t=std::clamp(t,0.,1.);best=std::min(best,QLineF(q,a+t*(b-a)).length());}return best;};
        auto lengthOf=[&](const QVector<QPointF>& line){double m=0;for(int i=1;i<line.size();++i)m+=QLineF(metric(line[i-1],line[0]),metric(line[i],line[0])).length();return m;};
        // Points every `spacing` metres along `line`, jittered with a fixed seed.
        auto sample=[&](const QVector<QPointF>& line,double spacing,int maxPoints,quint32 seed){QVector<QPointF> out;std::mt19937 rng(seed);std::uniform_real_distribution<double> j(-8,8);
            double next=0,walked=0;const auto o=line.front();
            for(int i=1;i<line.size()&&out.size()<maxPoints;++i){const auto a=metric(line[i-1],o),b=metric(line[i],o);const double seg=QLineF(a,b).length();
                while(next<=walked+seg&&out.size()<maxPoints){const auto p=a+(seg>0?(next-walked)/seg:0)*(b-a)+QPointF(j(rng),j(rng));
                    out.append({o.x()+p.x()/(111195.08*std::cos(o.y()*M_PI/180)),o.y()+p.y()/111195.08});next+=spacing;}
                walked+=seg;}
            return out;};
        std::printf("track,case,repeat,points,ok,request_ms,algorithm_ms,route_km,matched_km,dev_median_m,dev_p95_m,dev_max_m,status\n");
        struct Case{const char* name;QPointF to;bool outside;};
        for(const Case& tc:{Case{"inside-1km",QPointF(114.3290,30.5590),false},Case{"outside-reload",QPointF(114.3700,30.5800),true}}){
            for(int r=0;r<repeats;++r){
                app::NavigationWorkflow flow;QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
                flow.load(imported,origin.y(),origin.x(),tc.outside?1:2);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,180000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
                flow.plan(origin,tc.to);QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,60000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
                auto route=flow.state().route;
                if(tc.outside){ // keep the far part of the route, then reload only 1 km around the start
                    route=route.mid(route.size()/2);flow.load(imported,origin.y(),origin.x(),1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),3,180000);}
                for(const auto& p:sample(route,120,60,20261126+r))flow.addTrackPoint(p);
                const int before=done.count();QElapsedTimer t;t.start();flow.matchTrackPoints();
                QTRY_COMPARE_WITH_TIMEOUT(done.count(),before+1,300000);const double ms=t.nsecsElapsed()/1e6;const bool ok=done.last()[1].toBool();
                QVector<double> dev;for(const auto& p:flow.state().matched)dev.append(distanceToLine(p,route));std::sort(dev.begin(),dev.end());
                auto q=[&](double f){return dev.isEmpty()?0.:dev[std::min<qsizetype>(dev.size()-1,qsizetype(std::ceil(f*dev.size()))-1)];};
                std::printf("track,%s,%d,%d,%d,%.1f,%.1f,%.3f,%.3f,%.2f,%.2f,%.2f,%s\n",tc.name,r,int(flow.trackPoints().size()),int(ok),ms,ok?flow.lastResult().algorithmMs:0.,
                    lengthOf(route)/1000,ok?lengthOf(flow.state().matched)/1000:0.,q(.5),q(.95),dev.isEmpty()?0.:dev.last(),qPrintable(flow.status().replace(',',';').left(90)));std::fflush(stdout);
                QVERIFY2(ok,qPrintable(flow.status()));QVERIFY(flow.state().matched.size()>=2);
            }
        }
    }
    // Real acceptance (opt-in): map-page navigation with the app's own FMM lookup (no P1_FMM_*
    // variables): match, drag the vehicle off the route onto another street, reroute, release,
    // drive on and arrive. Rows: Hubei import (P1_REAL_MAP_CACHE, Wuchang/Xudong) and Singapore
    // import (P1_REAL_MAP_CACHE_SINGAPORE, Toa Payoh: dense roads, large UBODT).
    void realDriveReroute_data(){
        QTest::addColumn<QString>("variable");QTest::addColumn<QPointF>("centre");QTest::addColumn<QPointF>("start");QTest::addColumn<QPointF>("end");
        QTest::newRow("wuhan-xudong")<<QString("P1_REAL_MAP_CACHE")<<QPointF(114.3445,30.5895)<<QPointF(114.3385,30.5855)<<QPointF(114.3515,30.5935);
        QTest::newRow("singapore-toa-payoh")<<QString("P1_REAL_MAP_CACHE_SINGAPORE")<<QPointF(103.8565,1.3360)<<QPointF(103.8528,1.3365)<<QPointF(103.8605,1.3362);
    }
    void realDriveReroute(){QFETCH(QString,variable);QFETCH(QPointF,centre);QFETCH(QPointF,start);QFETCH(QPointF,end);
        const auto cache=qEnvironmentVariable(variable.toUtf8().constData());if(cache.isEmpty())QSKIP(qPrintable("Set "+variable+" for the real off-route drive"));
        QVERIFY2(qEnvironmentVariable("P1_FMM_EXECUTABLE").isEmpty(),"run without P1_FMM_* to exercise the app's own lookup");
        const auto imported=data::ImportedDataset(cache).summary();ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme);window.resize(1440,900);window.show();window.setCurrentPage("map");
        auto& flow=*window.findChild<app::NavigationWorkflow*>();QSignalSpy done(&flow,&app::NavigationWorkflow::completed);
        flow.load(imported,centre.y(),centre.x(),1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,180000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        flow.setRouteMode(app::RouteMode::Driving);if(qEnvironmentVariableIsSet("P1_REAL_ROUTE_ALGORITHM")){flow.setRouteAlgorithm(app::routeAlgorithmFromKey(qEnvironmentVariable("P1_REAL_ROUTE_ALGORITHM")));QTRY_VERIFY_WITH_TIMEOUT(flow.routeKernelReady(),30000);}
        flow.plan(start,end);QTRY_COMPARE_WITH_TIMEOUT(done.count(),2,60000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        auto* drive=window.findChild<ui::SimulatedDrive*>("simulatedDrive");QVERIFY(drive);drive->setAutoTick(false);drive->setVoiceEnabled(false);
        QVERIFY2(drive->start(),qPrintable(drive->lastError()));
        QElapsedTimer clock;clock.start();
        QTRY_VERIFY_WITH_TIMEOUT(!flow.liveNavigation().preparing&&flow.liveNavigation().matchStatus,120000);
        qInfo().noquote()<<"preparation"<<clock.elapsed()<<"ms ·"<<flow.status()<<flow.metrics();
        QVERIFY2(clock.elapsed()<30000,"preparation must not keep the drive unmatched for long");
        auto second=[&](int n=1){for(int i=0;i<n;++i){drive->tick(int(1000/drive->speedMultiplier()));
            QElapsedTimer w;w.start();while(flow.navigationTaskCount()&&w.elapsed()<15000)QTest::qWait(10);}};
        second(5);QVERIFY2(drive->matchedPosition(),qPrintable(flow.status()+" / "+drive->phase()));
        qInfo().noquote()<<"per-fix match"<<flow.liveNavigation().matchMs<<"ms (fix spacing 1000 ms)";
        QVERIFY2(flow.liveNavigation().matchMs<1000,"each match must finish before the next 1 Hz fix");
        QVERIFY2(*drive->matchedDistanceToRouteM()<15,qPrintable(QString::number(*drive->matchedDistanceToRouteM())));
        // Off the route: 150 m to the north-west of the vehicle, roughly perpendicular to this north-east route.
        const auto at=*drive->truePosition();const QPointF off(at.x()-0.0011,at.y()+0.0009);
        const auto routeBefore=flow.state().route;
        QStringList rejected;QObject::connect(&flow,&app::NavigationWorkflow::navigationRerouteFinished,&flow,
            [&](const contracts::RoutePlanResult&,const QString& error){if(!error.isEmpty())rejected<<error;});
        drive->beginDrag();drive->dragTo(off);
        int seconds=0;for(;seconds<60&&drive->rerouteCount()==0;++seconds)second();
        qInfo().noquote()<<"reroute after"<<seconds<<"simulated s ·"<<flow.status()<<"·"<<drive->phase()<<"· rerouteError"<<flow.liveNavigation().rerouteError
                         <<"· matched distance"<<drive->matchedDistanceToRouteM().value_or(-1)<<"· rejected:"<<rejected.join(" | ");
        QVERIFY2(drive->rerouteCount()>=1,qPrintable(flow.status()+" / "+flow.liveNavigation().rerouteError));
        // Rerouting starts on the vehicle's current edge: accepted at the first attempt (3 s rule + 1 fix).
        QVERIFY2(rejected.isEmpty()&&seconds<=10,qPrintable(rejected.join(" | ")));
        QVERIFY(flow.state().route!=routeBefore);
        const auto captures=qEnvironmentVariable("P1_BUSINESS_CAPTURE_DIR");
        if(!captures.isEmpty()){second(3);QTest::qWait(800);QVERIFY(QDir().mkpath(captures));QVERIFY(window.grab().save(QDir(captures).filePath(QString(QTest::currentDataTag())+"-drive-reroute.png")));}
        drive->endDrag();QVERIFY(drive->onRoute());
        drive->setSpeedMultiplier(4.0);
        for(seconds=0;seconds<900&&!drive->arrived();++seconds)second();
        qInfo().noquote()<<"arrival after"<<seconds<<"ticks ·"<<drive->phase()<<"· reroutes"<<drive->rerouteCount();
        QVERIFY2(drive->arrived(),qPrintable(flow.status()+" / "+drive->phase()));
        qInfo().noquote()<<"spoken:"<<drive->spokenLog().join(" / ");
        // Rejected attempts are retried silently: at most one off-route prompt per applied reroute (+1 still pending).
        QVERIFY(drive->spokenLog().count(QStringLiteral("您已偏离路线，正在重新规划"))<=drive->rerouteCount()+1);
    }
    void pairedScenario(){const auto cache=qEnvironmentVariable("P1_REAL_MAP_CACHE");if(cache.isEmpty())QSKIP("real map cache required");
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme);window.show();window.setCurrentPage("map");auto& flow=*window.findChild<app::NavigationWorkflow*>();
        QSignalSpy done(&flow,&app::NavigationWorkflow::completed);flow.load(data::ImportedDataset(cache).summary(),30.593,114.305,1);
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,180000);QVERIFY2(done.last()[1].toBool(),qPrintable(flow.status()));
        QJsonArray samples;
        const auto evidence=qEnvironmentVariable("P1_BUSINESS_EVIDENCE_DIR");
        if(!evidence.isEmpty()){
            const auto roads=flow.state().network->roads;QFile f(QDir(evidence).filePath("shared-region.osm"));QVERIFY(f.open(QIODevice::WriteOnly));
            QXmlStreamWriter xml(&f);xml.setAutoFormatting(true);xml.writeStartDocument();xml.writeStartElement("osm");xml.writeAttribute("version","0.6");xml.writeAttribute("generator","P1 shared public road snapshot");
            for(quint32 i=0;i<roads->nodeCount();++i){const auto& n=roads->nodeAt(i);xml.writeStartElement("node");xml.writeAttribute("id",QString::number(n.id));
                xml.writeAttribute("lat",QString::number(n.lat,'g',17));xml.writeAttribute("lon",QString::number(n.lon,'g',17));xml.writeEndElement();}
            for(quint32 i=0;i<roads->wayCount();++i){const auto& way=roads->wayAt(i);xml.writeStartElement("way");xml.writeAttribute("id",QString::number(way.id));
                for(auto id:roads->wayNodeIds(i)){xml.writeStartElement("nd");xml.writeAttribute("ref",QString::number(id));xml.writeEndElement();}
                for(const auto& t:roads->wayTags(i)){xml.writeStartElement("tag");xml.writeAttribute("k",roads->stringAt(t.key));xml.writeAttribute("v",roads->stringAt(t.value));xml.writeEndElement();}
                xml.writeEndElement();}
            xml.writeEndElement();xml.writeEndDocument();QVERIFY(!xml.hasError());f.close();
        }
        QPointF start,end;bool scenario=false;const auto ds=flow.state().network->roads;
        for(quint32 wi=0;wi<ds->wayCount();++wi){const auto& way=ds->wayAt(wi);
            if(!way.attributes.isRoutable()||way.refCount<3||way.attributes.roadClass!=data::RoadClass::Residential)continue;
            const auto ni=ds->wayNodePool().at(int(way.refFirst)),nj=ds->wayNodePool().at(int(way.refFirst+way.refCount-1));
            const auto& a=ds->nodeAt(ni);const auto& b=ds->nodeAt(nj);
            if(ni==nj||ds->nearestNode(a.lat,a.lon)!=ni||ds->nearestNode(b.lat,b.lon)!=nj)continue;
            start={a.lon,a.lat};end={b.lon,b.lat};if(way.attributes.isOnewayReversed())std::swap(start,end);scenario=true;break;}
        QVERIFY(scenario);
        for(int i=-1;i<10;++i){QEventLoop loop;QElapsedTimer clock;double elapsed=0;bool ok=false;
            auto connection=connect(&flow,&app::NavigationWorkflow::completed,&loop,[&](const QString&,bool success){elapsed=clock.nsecsElapsed()/1e6;ok=success;loop.quit();});
            QTimer::singleShot(30000,&loop,&QEventLoop::quit);clock.start();flow.plan(start,end);loop.exec();disconnect(connection);
            QVERIFY2(ok,qPrintable(flow.status()));if(i>=0)samples.append(QJsonObject{{"request_to_result_ms",elapsed},{"worker_ms",flow.lastResult().elapsedMs},
                {"algorithm_ms",flow.lastResult().algorithmMs},{"distance_m",flow.state().distanceM},{"edges",flow.lastResult().count}});}
        auto* map=window.findChild<QWidget*>("mapPage");auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("realDataset").toBool(),10000);
        QJsonArray redraws;
        for(int i=-1;i<10;++i){QEventLoop loop;QElapsedTimer clock;
            auto c=connect(map,SIGNAL(framePublished()),&loop,SLOT(quit()));
            QTimer::singleShot(10000,&loop,&QEventLoop::quit);clock.start();
            window.findChild<QAction*>("fitRoadNetwork")->trigger();loop.exec();disconnect(c);
            if(i>=0)redraws.append(QJsonObject{{"request_to_frame_ms",clock.nsecsElapsed()/1e6},
                {"worker_ms",canvas->property("renderElapsedMs").toDouble()},{"base_cache_hit",canvas->property("cacheHit").toBool()}});}
        const auto network=flow.state().network;const auto bounds=network->roads->bounds();
        double width=(network->project({bounds.maxLon,bounds.centerLat()}).x()-network->project({bounds.minLon,bounds.centerLat()}).x())*1.1;
        double height=(network->project({bounds.centerLon(),bounds.maxLat}).y()-network->project({bounds.centerLon(),bounds.minLat}).y())*1.1;
        const double aspect=double(canvas->width())/canvas->height();width=std::max(width,height*aspect);height=width/aspect;
        const QJsonObject viewport{{"width_px",canvas->width()},{"height_px",canvas->height()},
            {"width_m",width},{"height_m",height},{"center_lon",bounds.centerLon()},{"center_lat",bounds.centerLat()}};
        const QJsonObject output{{"input","Hubei PBF b099af20e3e02e13a68ec958ae2a5f05ec28f21664dede7eb33f76b20eca0ffe"},
            {"warmups",1},{"repeats",10},{"start",QJsonArray{start.x(),start.y()}},{"end",QJsonArray{end.x(),end.y()}},
            {"policy","regional shortest distance, node snap <=500m, no turn restrictions"},{"samples",samples},{"redraws",redraws},{"viewport",viewport}};
        qInfo().noquote()<<"P1_ROUTE_MEASUREMENTS"<<QJsonDocument(output).toJson(QJsonDocument::Compact);
    }
private:std::unique_ptr<QTemporaryDir> dir_;double blue_=0;QString source_;app::ImportResult imported_;
};
QTEST_MAIN(BusinessTests)
#include "BusinessTests.moc"
