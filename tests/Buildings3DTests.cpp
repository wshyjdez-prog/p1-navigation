#include "app/MainWindow.h"
#include "app/NavigationWorkflow.h"
#include "data/import/OsmImportParser.h"
#include "data/import/Sqlite.h"
#include "pal/linux/renderer/BuildingMesh.h"
#include "pal/linux/renderer/MapCamera.h"
#include "ui/common/Theme.h"
#include "ui/map/BuildingStore.h"
#include "ui/map/FollowCamera.h"
#include "ui/map/SceneLabels.h"
#include "ui/map/SimulatedDrive.h"
#include "ui/map/TilePyramid.h"
#include <QtTest>
#include <QAction>
#include <QElapsedTimer>
#include <QMenu>
#include <QOpenGLWidget>
#include <QPushButton>
#include <QTemporaryDir>
using namespace p1;
using renderer::MapCamera;
namespace {
double area(const renderer::BuildingMesh& m,bool roof){
    double sum=0;for(size_t i=0;i+2<m.indices.size();i+=3){const auto &a=m.vertices[m.indices[i]],&b=m.vertices[m.indices[i+1]],&c=m.vertices[m.indices[i+2]];
        if((a.shade==renderer::kRoofShade)!=roof)continue;
        const QVector3D u(float((b.x-a.x)*renderer::kMeshUnit),float((b.y-a.y)*renderer::kMeshUnit),float((b.z-a.z)*.1)),v(float((c.x-a.x)*renderer::kMeshUnit),float((c.y-a.y)*renderer::kMeshUnit),float((c.z-a.z)*.1));
        sum+=QVector3D::crossProduct(u,v).length()/2;}
    return sum;}
QVector<QPointF> box(double x,double y,double w,double h){return {{x,y},{x+w,y},{x+w,y+h},{x,y+h},{x,y}};}
QByteArray square(int first,double lon,double lat,double size){QByteArray out;const double at[4][2]={{0,0},{1,0},{1,1},{0,1}};
    for(int i=0;i<4;++i)out+=QString("<node id=\"%1\" lon=\"%2\" lat=\"%3\"/>").arg(first+i).arg(lon+at[i][0]*size,0,'f',7).arg(lat+at[i][1]*size,0,'f',7).toUtf8();return out;}
QByteArray way(int id,int first,const QByteArray& tags){QByteArray out="<way id=\""+QByteArray::number(id)+"\">";for(int i:{0,1,2,3,0})out+="<nd ref=\""+QByteArray::number(first+i)+"\"/>";return out+tags+"</way>";}
QByteArray tag(const char* k,const char* v){return QByteArray("<tag k=\"")+k+"\" v=\""+v+"\"/>";}
}
class Buildings3DTests:public QObject{
    Q_OBJECT
    QTemporaryDir dir_;
    app::ImportResult import(){
        QFile f(dir_.filePath("b.osm"));if(!f.open(QIODevice::WriteOnly))return {};
        // 1 tagged height, 2 levels, 3 no height (in the height file), 4 none anywhere,
        // 5 outline with parts 6 (own height, raised) and 7 (takes the outline's), 8 wrong tag replaced by the file.
        const double s=.0003;QByteArray nodes,ways;const char* const lines[]={"height=30 m","building:levels=5","","","height=40","","","building:levels=1"};
        for(int i=0;i<8;++i){const bool part=i==5||i==6;const double lon=part?114.3040+(i-5)*s/2:114.3+i*.001;
            nodes+=square(100*(i+1),lon,30.593,part?s/2+1e-6:s);QByteArray tags=tag(part?"building:part":"building","yes");
            const QByteArray extra=lines[i];if(!extra.isEmpty())tags+=tag(extra.left(extra.indexOf('=')).constData(),extra.mid(extra.indexOf('=')+1).constData());
            if(i==5)tags+=tag("height","60")+tag("min_height","10");
            ways+=way(i+1,100*(i+1),tags);}
        nodes+=square(2000,114.299,30.592,.01);
        f.write("<osm version=\"0.6\">"+nodes+ways+"<way id=\"50\"><nd ref=\"2000\"/><nd ref=\"2001\"/>"+tag("highway","residential")+"</way></osm>");f.close();
        return data::OsmImportParser(dir_.filePath("cache")).parse(f.fileName(),{},{},{});}
    void heightFile(){
        QDir().mkpath(dir_.filePath("heights"));data::detail::Db db(dir_.filePath("heights/test.sqlite"));
        db.exec("CREATE TABLE metadata(key TEXT PRIMARY KEY,value TEXT);INSERT INTO metadata VALUES('bounds','[114.2,30.5,114.4,30.7]');"
            "CREATE TABLE heights(osm_type INTEGER,osm_id INTEGER,height_dm INTEGER,base_dm INTEGER,source INTEGER,PRIMARY KEY(osm_type,osm_id));"
            "INSERT INTO heights VALUES(1,1,999,0,2),(1,3,125,0,2),(1,8,210,0,3);");}
private slots:
    void initTestCase(){QVERIFY(dir_.isValid());QCoreApplication::setOrganizationName("P1Linux");QCoreApplication::setApplicationName("p1-buildings3d-tests");
        heightFile();qputenv("P1_BUILDING_HEIGHTS_DIR",dir_.filePath("heights").toUtf8());}
    void cameraAgreesWithFlatMapAndItself(){
        MapCamera camera{QRectF(1000,2000,1600,1000),{1280,800}};
        QCOMPARE(camera.screen({1000,3000}),QPointF(0,0));QCOMPARE(camera.screen({2600,2000}),QPointF(1280,800));
        const MapCamera flat=camera;camera.pitch=1e-9; // the tilted formulas end in the flat map
        for(QPointF p:{QPointF(1100,2100),QPointF(2500,2900),QPointF(1800,2500)})QVERIFY(QLineF(camera.screen(p),flat.screen(p)).length()<1e-4);
        for(double pitch:{20.,50.,MapCamera::kMaxPitch})for(double bearing:{0.,37.,180.,301.}){
            camera.pitch=pitch;camera.bearing=bearing;const auto matrix=camera.matrix();const auto centre=camera.view.center();
            QVERIFY(QLineF(camera.screen(centre),QPointF(640,400)).length()<1e-6);
            for(QPointF at:{QPointF(0,0),QPointF(1280,0),QPointF(1280,800),QPointF(0,800),QPointF(300,650)}){
                const auto world=camera.ground(at);QVERIFY2(QLineF(camera.screen(world),at).length()<1e-6,"ground and screen are inverse");
                for(double up:{0.,25.}){const auto c=matrix*QVector4D(float(world.x()-centre.x()),float(world.y()-centre.y()),float(up),1);
                    const QPointF gl((c.x()/c.w()+1)*640,(1-c.y()/c.w())*400);const auto p=camera.project(world,up);
                    QVERIFY(p);QVERIFY2(QLineF(gl,*p).length()<.05,"OpenGL and labels agree");QVERIFY(std::abs(c.z())<=c.w());}}
        }
        camera.pitch=50;camera.bearing=90;QVERIFY(camera.screen(camera.view.center()+QPointF(100,0)).y()<400); // east is up
    }
    void linesBehindTheEyeAreCut(){
        MapCamera camera{QRectF(0,0,1600,1000),{1280,800},50,0};
        const auto parts=camera.screenLine({{800,600},{800,-9000},{900,-9000},{900,600}});
        QCOMPARE(parts.size(),2);QCOMPARE(parts[0].size(),2);QCOMPARE(parts[1].size(),2);
        QCOMPARE(parts[0][0],camera.screen({800,600}));QVERIFY(parts[0][1].y()>800&&parts[1][0].y()>800);
        QCOMPARE(camera.screenLine({{800,600},{900,600}}).size(),1);QVERIFY(camera.screenLine({{800,-9000},{900,-9000}}).isEmpty());
    }
    void vehicleMovesSmoothlyAlongTheRoute(){
        // 200 m east, then 200 m north; one matched position a second at 10 m/s with some jitter.
        const auto origin=ui::mapProject({114.3,30.6});auto geo=[&](double x,double y){return ui::mapUnproject(origin+QPointF(x,y));};
        const QVector<QPointF> route{geo(0,0),geo(200,0),geo(200,200)};ui::VehicleTrack track;track.setRoute(route,0);QVERIFY(!track.pose(0));
        auto at=[](double s){return s<200?QPointF(s,0):QPointF(200,s-200);};
        const double jitter[]={0,3,-3,2,-4};double slowest=1e9,fastest=0,behind=0;std::optional<ui::VehiclePose> last;
        for(int frame=0;frame<=35*30;++frame){const double now=frame/30.;
            if(frame%30==0){const double s=std::min(390.,10*now+jitter[(frame/30)%5]+5);const auto p=at(s);
                track.add(geo(p.x(),p.y()),ui::RouteSplit{s<200?0:1,geo(p.x(),p.y())},90,now);}
            const auto pose=track.pose(now);QVERIFY(pose&&pose->onRoute);const auto p=pose->world-origin;
            QVERIFY2(std::abs(p.y())<.01||std::abs(p.x()-200)<.01,"stays on the route, also around the corner");
            if(last&&now>4){const double step=QLineF(last->world,pose->world).length();const double turn=std::abs(std::remainder(pose->bearing-last->bearing,360.));
                slowest=std::min(slowest,step*30);fastest=std::max(fastest,step*30);QVERIFY(turn<12);
                behind=std::max(behind,10*now+5-(std::abs(p.y())<.01&&p.x()<200?p.x():200+p.y()));}
            last=pose;if(now>30)break;}
        QVERIFY2(slowest>1&&fastest<20,qPrintable(QString("%1..%2 m/s").arg(slowest).arg(fastest))); // no stops, no jumps
        QVERIFY2(behind<20,qPrintable(QString::number(behind)));QVERIFY(std::abs(std::remainder(last->bearing,360.))<1); // heading north now
        // A position a little behind does not turn or roll the vehicle back.
        const auto before=track.pose(40.);const auto back=before->world-origin-QPointF(0,8);
        track.add(geo(back.x(),back.y()),ui::RouteSplit{1,geo(back.x(),back.y())},0,41);QVERIFY(QLineF(track.pose(43)->world,before->world).length()<.01);
        // Off the route: straight to the matched position; a new route keeps the place.
        track.add(geo(260,260),std::nullopt,0,44);const auto off=track.pose(50);QVERIFY(!off->onRoute&&QLineF(off->world,origin+QPointF(260,260)).length()<.01);
        track.setRoute({geo(262,260),geo(400,260)},50);QVERIFY(QLineF(track.pose(50.1)->world,off->world).length()<.01);
        track.add(geo(270,260),ui::RouteSplit{0,geo(270,260)},90,51);QVERIFY(QLineF(track.pose(51.001)->world,off->world).length()<1);
        QVERIFY(track.pose(60)->onRoute);
    }
    void followCameraKeepsTheVehicleInPlace(){
        const QSize size(1280,800);const ui::VehiclePose vehicle{{5000,7000},300,{}};ui::FollowCamera follow;
        const MapCamera overview{QRectF(0,0,16000,10000),size};follow.start(overview,10);
        auto camera=follow.update(vehicle,10,.86,50,size,10);QVERIFY(QLineF(camera.view.center(),overview.view.center()).length()<1e-6&&camera.pitch==0);
        double pitch=0;for(double t=10;t<11;t+=.03){camera=follow.update(vehicle,10,.86,50,size,t);QVERIFY(camera.pitch>=pitch&&camera.view.width()<16001);pitch=camera.pitch;}
        QCOMPARE(camera.pitch,50.);QVERIFY(std::abs(std::remainder(camera.bearing-300,360.))<1e-6);
        auto inPlace=[&]{return QLineF(camera.screen(vehicle.world),QPointF(640,800*ui::FollowCamera::kVehicleY)).length()<1e-6;};QVERIFY(inPlace());
        // Straight ahead of the vehicle is straight up on the screen.
        const auto ahead=camera.screen(vehicle.world+QPointF(std::sin(300*M_PI/180),std::cos(300*M_PI/180))*100);QVERIFY(std::abs(ahead.x()-640)<1e-6&&ahead.y()<500);
        const double slow=camera.view.width();for(double t=11;t<20;t+=.03)camera=follow.update(vehicle,30,.86,50,size,t);QVERIFY(camera.view.width()>slow*1.5&&inPlace());
        const double fast=camera.view.width();follow.zoom(.5);camera=follow.update(vehicle,30,.86,50,size,20);QVERIFY(std::abs(camera.view.width()/fast-.5)<.01&&inPlace());
    }
    void namesStayUpright(){
        ui::SceneLabels names;QVector<ui::SceneLabel> all;
        auto road=[&](qint64 id,QPointF a,QPointF b,const char* name){auto l=*ui::makeRoadLabel(12,name,{a,b});l.id=id;all.append({l,{a,b}});};
        road(1,{-300,0},{300,0},"东西路");road(2,{200,-300},{200,300},"南北路");road(3,{-300,3},{300,3},"重叠路");names.setLabels(all);
        for(double bearing:{0.,45.,90.,135.,180.,225.,270.,315.}){
            const MapCamera camera{QRectF(-400,-250,800,500),{1280,800},50,bearing};names.invalidate();const auto placed=names.place(camera,{},bearing);
            QCOMPARE(placed.size(),2);for(const auto& l:placed){QVERIFY(std::abs(l.angleDeg)<=110);
                // The text runs along its road as seen on the screen.
                const auto& path=all[l.id-1].path;const auto a=*camera.project(path[0]*.3+path[1]*.7),b=*camera.project(path[0]*.7+path[1]*.3);
                QVERIFY2(std::abs(std::remainder(std::atan2(b.y()-a.y(),b.x()-a.x())*180/M_PI-l.angleDeg,180.))<4,qPrintable(l.text));}}
        // Turning slowly through "straight ahead" must not flip the text back and forth.
        int flips=0;std::optional<double> before;names.setLabels({all[1]});
        for(int i=0;i<200;++i){const MapCamera camera{QRectF(-200,-250,800,500),{1280,800},50,4*std::sin(i*.3)};const auto placed=names.place(camera,{},1000+i*.03);QCOMPARE(placed.size(),1);
            if(before&&std::abs(placed[0].angleDeg-*before)>90)++flips;before=placed[0].angleDeg;}
        QCOMPARE(flips,0);
        const MapCamera camera{QRectF(-200,-250,800,500),{1280,800},50,0};QVERIFY(names.place(camera,{QRectF(0,0,1280,800)},2000).isEmpty());
    }
    void meshGeometry(){
        renderer::BuildingShape b;b.outer=box(10,10,20,30);b.holes={box(15,15,5,5)};b.height=12;b.base=2;
        auto reversed=b;std::reverse(reversed.outer.begin(),reversed.outer.end());
        for(const auto& shape:{b,reversed}){const auto m=renderer::buildMesh({shape},false);
            QCOMPARE(m.buildings,1);QVERIFY(std::abs(area(m,true)-575)<.01);QVERIFY(std::abs(area(m,false)-1200)<.01);
            for(const auto& v:m.vertices)QVERIFY(v.z==20||v.z==120);}
        // Nothing to draw: no height, a line, a point.
        auto none=b;none.height=2;renderer::BuildingShape line;line.outer={{0,0},{5,0},{0,0}};line.height=5;QCOMPARE(renderer::buildMesh({none,line},false).buildings,0);
    }
    void simplifiedMeshKeepsShape(){
        renderer::BuildingShape round;for(int i=0;i<72;++i)round.outer.append({40*std::cos(i*M_PI/36),40*std::sin(i*M_PI/36)});round.height=50;
        renderer::BuildingShape shed;shed.outer=box(100,100,5,5);shed.height=3;
        const auto full=renderer::buildMesh({round,shed},false),far=renderer::buildMesh({round,shed},true);
        QCOMPARE(full.buildings,2);QCOMPARE(far.buildings,1);QVERIFY(far.triangles()*3<full.triangles());
        QVERIFY(std::abs(area(far,true)/(area(full,true)-25)-1)<.06);
    }
    void heightsFromTagsFileAndParts(){
        const auto entry=import();QVERIFY2(entry.ok,qPrintable(entry.error));
        QHash<qint64,data::MapArea> areas;data::visitMapAreas(entry,{},[&](const data::MapArea& a){areas.insert(a.osmId,a);},{});
        QCOMPARE(areas[1].height,30.f);QCOMPARE(areas[2].height,16.f);QCOMPARE(areas[3].height,0.f);QCOMPARE(areas[6].base,10.f);
        QVERIFY(areas[6].part&&areas[7].part&&!areas[5].part);QCOMPARE(areas[1].osmType,1);
        const auto path=dir_.filePath("index.sqlite");const auto stats=ui::buildBuildingIndex(entry,{},path,{dir_.filePath("heights")},{});
        QCOMPARE(stats.buildings,8);QCOMPARE(stats.filled,2);QCOMPARE(stats.flat,1);
        QVector<float> heights;const int z=1<<ui::BuildingStore::kTileZoom;const auto p=ui::mapProject({114.3035,30.5931});const double step=40075016.68557849/z;
        const int x=int((p.x()/step)+z/2.),y=int(z/2.-p.y()/step);
        for(int dx=-2;dx<=2;++dx)for(int dy=-1;dy<=1;++dy)for(const auto& b:ui::readBuildingTile(path,x+dx,y+dy)){heights.append(b.height);QVERIFY(b.outer.size()>=4);}
        std::sort(heights.begin(),heights.end());
        QCOMPARE(heights,(QVector<float>{12.5f,16,21,30,40,60})); // own tag beats the file; the outline of 5 is replaced by its parts
        auto cancelled=std::make_shared<std::atomic_bool>(true);const auto other=dir_.filePath("cancelled.sqlite");
        QVERIFY_EXCEPTION_THROWN(ui::buildBuildingIndex(entry,{},other,{},cancelled),std::runtime_error);QVERIFY(!QFile::exists(other));
        // Without the table (older import caches) everything else still works.
        {data::detail::Db db(entry.cachePath);db.exec("DROP TABLE building_heights");}
        QCOMPARE(ui::buildBuildingIndex(entry,{},path,{dir_.filePath("heights")},{}).filled,3);
    }
    void storeLoadsAndClears(){
        const auto entry=import();QVERIFY(entry.ok);
        ui::BuildingStore store;const auto directory=dir_.filePath("store");store.setDataset(entry,{},directory);
        const auto c=ui::mapProject({114.3035,30.5931});MapCamera camera{QRectF(c.x()-500,c.y()-312.5,1000,625),{1280,800},50,30};
        QVERIFY(store.tiles(camera).isEmpty());int buildings=0;
        QTRY_VERIFY_WITH_TIMEOUT((buildings=0,[&]{for(const auto& t:store.tiles(camera))buildings+=t.mesh->buildings;return store.complete()&&buildings==6;}()),10000);
        MapCamera high=camera;high.view=QRectF(c.x()-5000,c.y()-3125,10000,6250);QVERIFY(store.tiles(high).isEmpty()); // too far out
        store.clear();QVERIFY(store.tiles(camera).isEmpty());QVERIFY(QDir(directory).removeRecursively());
    }
    // No GPU: the flat map stays on the CPU path; the 3D city is drawn with emulated OpenGL into
    // an image, never with an OpenGL widget. Where not even that works the map stays flat.
    void cityWithoutGpu(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_.filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* view=window.findChild<QAction*>("map3dLayer");auto* flatLayer=window.findChild<QAction*>("mapFlatLayer");auto* gpu=window.findChild<QAction*>("mapGpuRendering");QVERIFY(canvas&&view&&flatLayer&&gpu);
        if(canvas->property("gpuAvailable").toBool()||!canvas->property("openGlAvailable").toBool())QSKIP("this device has a GPU, or OpenGL is turned off");
        const auto entry=import();QVERIFY(entry.ok);auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(entry,30.593,114.3035,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool(),10000);
        auto* page=window.findChild<QWidget*>("mapPage");auto active=[&]{return canvas->property("gpuActive").toBool();};auto notice=[&]{return canvas->property("mapNotice").toString();};
        QVERIFY(!window.findChild<QWidget*>("mapGlLayer"));QVERIFY(view->isEnabled()&&!view->isChecked()&&view->text()=="3D 城市图层");QVERIFY(!gpu->isEnabled()&&!active());
        QTest::qWait(400);const auto flat=canvas->grab().toImage();
        view->trigger();QVERIFY(view->isChecked()&&active()&&!gpu->isChecked());QVERIFY2(notice().contains("没有 GPU"),qPrintable(notice()));
        QVERIFY(QTest::qWaitFor([&]{return notice().contains("不可用")||(canvas->property("map3dShown").toBool()&&canvas->property("buildingCount").toInt()==6&&canvas->property("buildingsComplete").toBool());},10000));
        if(notice().contains("不可用")){QVERIFY2(notice().contains("OpenGL"),qPrintable(notice()));QTRY_VERIFY(!view->isChecked()&&!active());QCOMPARE(canvas->property("map3dShown").toBool(),false);return;}
        // Map tiles still arrive after the tilt: wait until the ground has not been drawn for half a second.
        QElapsedTimer waited;waited.start();bool still=false;while(!still&&waited.elapsed()<15000){canvas->setProperty("groundPaintMs",-1);QTest::qWait(500);still=canvas->property("groundPaintMs").toDouble()<0;}QVERIFY(still);
        QCOMPARE(canvas->property("mapPitch").toDouble(),54.);const auto tilted=canvas->grab().toImage(); // what is on the screen, buttons included
        if(!qEnvironmentVariableIsEmpty("P1_TEST_SHOTS"))tilted.save(qEnvironmentVariable("P1_TEST_SHOTS")+"/test-3d-cpu.png");
        QCOMPARE(tilted.size(),flat.size());int changed=0,samples=0;for(int y=0;y<flat.height();y+=4)for(int x=0;x<flat.width();x+=4){++samples;changed+=std::abs(qGray(flat.pixel(x,y))-qGray(tilted.pixel(x,y)))>6;}
        QVERIFY2(changed>samples/50,qPrintable(QString("%1 of %2").arg(changed).arg(samples)));
        // Repainting without a movement does not draw the ground again.
        const auto painted=canvas->property("gpuFrames").toULongLong();canvas->setProperty("groundPaintMs",-1);canvas->update();
        QTRY_VERIFY(canvas->property("gpuFrames").toULongLong()>painted);QCOMPARE(canvas->property("groundPaintMs").toDouble(),-1.);
        // Back to the flat map, the same picture as before; OpenGL has stopped.
        flatLayer->trigger();QVERIFY(!view->isChecked()&&active());QTRY_VERIFY_WITH_TIMEOUT(!active(),3000);QCOMPARE(canvas->property("map3dShown").toBool(),false);
        const auto frames=canvas->property("gpuFrames").toULongLong();QTest::qWait(500);QMetaObject::invokeMethod(page,"zoomIn");QTest::qWait(300);QCOMPARE(canvas->property("gpuFrames").toULongLong(),frames);
        // Navigation starts flat, as the user decided for machines without a GPU, but keeps a chosen 3D city.
        flow->setEndpoint(true,{114.300,30.592});flow->setEndpoint(false,{114.308,30.592});flow->plan({114.300,30.592},{114.308,30.592});QTRY_VERIFY_WITH_TIMEOUT(!flow->busy()&&flow->state().route.size()>1,10000);
        auto* drive=window.findChild<ui::SimulatedDrive*>("simulatedDrive");auto* start=window.findChild<QPushButton*>("navigationStart");QVERIFY(drive&&start);
        start->click();QVERIFY2(drive->active(),qPrintable(drive->lastError()));QVERIFY(!view->isChecked()&&!active());
        view->trigger();QVERIFY(active()&&canvas->property("navigationFollowing").toBool());QTRY_VERIFY_WITH_TIMEOUT(drive->matchedPosition().has_value(),10000);QTest::qWait(1500);
        QCOMPARE(canvas->property("mapPitch").toDouble(),54.);window.findChild<QPushButton*>("navigationStop")->click();QVERIFY(view->isChecked()&&active());
        start->click();QVERIFY(canvas->property("navigationFollowing").toBool());drive->stop();
        // Often and quickly: ends in the state chosen last.
        for(int i=0;i<10;++i){(i%2?view:flatLayer)->trigger();QTest::qWait(40);}
        QVERIFY(view->isChecked()&&active());flatLayer->trigger();QTRY_VERIFY_WITH_TIMEOUT(!active(),3000);
    }
    void switchNeedsGpu(){
        ui::Theme theme;theme.apply(*qApp);app::MainWindow window(theme,nullptr,dir_.filePath("cache"));window.resize(1200,800);window.show();window.setCurrentPage("map");
        auto* canvas=window.findChild<QWidget*>("mapRenderCanvas");auto* view=window.findChild<QAction*>("map3dLayer");auto* flatLayer=window.findChild<QAction*>("mapFlatLayer");auto* button=window.findChild<QPushButton*>("mapLayerButton");QVERIFY(canvas&&view&&flatLayer&&button);
        QVERIFY(button->isVisible()&&flatLayer->isChecked());
        if(!canvas->property("openGlAvailable").toBool()){ // no OpenGL at all: the reason is in the menu
            QVERIFY(!view->isEnabled()&&!view->isChecked()&&view->text().startsWith("3D 城市图层（"));view->trigger();QVERIFY(flatLayer->isChecked()&&!canvas->property("map3d").toBool());return;}
        if(!canvas->property("gpuAvailable").toBool())QSKIP("no GPU (P1_MAP_GPU=software on a display runs it with emulated OpenGL)");
        // Needs OpenGL on a display; without a GPU run it with P1_MAP_GPU=software.
        const auto entry=import();QVERIFY(entry.ok);auto* flow=window.findChild<app::NavigationWorkflow*>();QSignalSpy done(flow,&app::NavigationWorkflow::completed);
        flow->load(entry,30.593,114.3035,1);QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        QVERIFY(view->isEnabled()&&!view->isChecked());QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool(),10000);
        auto* page=window.findChild<QWidget*>("mapPage");auto zoom=[&](const char* way,int times){for(int i=0;i<times;++i)QMetaObject::invokeMethod(page,way);};
        auto pitch=[&]{return canvas->property("mapPitch").toDouble();};auto shown=[&]{return canvas->property("map3dShown").toBool();};
        // The button opens the choice of layers.
        auto* menu=window.findChild<QMenu*>("mapLayerMenu");QVERIFY(menu);button->click();QVERIFY(menu->isVisible());menu->close();
        // Too far out for buildings the 3D city is the flat map; it tilts from level 16 on and back again.
        zoom("zoomOut",8);view->trigger();QVERIFY(canvas->property("map3d").toBool());QTest::qWait(500);QVERIFY(!shown());QCOMPARE(pitch(),0.);
        zoom("zoomIn",12);QTRY_COMPARE_WITH_TIMEOUT(pitch(),54.,3000);QVERIFY(shown());
        zoom("zoomOut",12);QTRY_COMPARE_WITH_TIMEOUT(pitch(),0.,3000);QVERIFY(!shown()&&canvas->property("mapBearing").toDouble()==0&&view->isChecked());
        flatLayer->trigger();QVERIFY(!canvas->property("map3d").toBool());QVERIFY(QMetaObject::invokeMethod(window.findChild<QAction*>("fitRoadNetwork"),"trigger"));zoom("zoomIn",2);
        QTest::qWait(400);QTRY_VERIFY_WITH_TIMEOUT(canvas->property("tilesComplete").toBool(),10000);
        // The layer's own framebuffer: QWidget::grab() would lose what QPainter adds to OpenGL.
        auto* layer=qobject_cast<QOpenGLWidget*>(window.findChild<QWidget*>("mapGlLayer"));QVERIFY(layer);
        const auto flat=layer->grabFramebuffer();view->trigger();QVERIFY(view->isChecked()&&canvas->property("map3d").toBool());
        QTRY_VERIFY2_WITH_TIMEOUT(canvas->property("buildingCount").toInt()==6&&canvas->property("buildingsComplete").toBool(),
            qPrintable(QString("%1 buildings, view %2 m, notice %3").arg(canvas->property("buildingCount").toInt()).arg(canvas->property("viewWidthMetres").toDouble()).arg(canvas->property("mapNotice").toString())),8000);QTest::qWait(500);
        QCOMPARE(canvas->property("mapPitch").toDouble(),54.);const auto tilted=layer->grabFramebuffer();QVERIFY(tilted!=flat);
        // Scale bar and attribution are still painted, on top of the ground.
        const double dpr=double(tilted.width())/layer->width();int same=0;const QRect corner(QPoint(int((layer->width()-63)*dpr),int((layer->height()-28)*dpr)),QSize(int(32*dpr),int(2*dpr)));
        for(int x=corner.left();x<corner.right();++x)same+=qGray(tilted.pixel(x,corner.center().y()))<180;QVERIFY2(same>corner.width()*9/10,qPrintable(QString::number(same)));
        if(!qEnvironmentVariableIsEmpty("P1_TEST_SHOTS"))tilted.save(qEnvironmentVariable("P1_TEST_SHOTS")+"/test-3d.png");
        // Ctrl+drag turns and tilts; a plain drag keeps the ground under the pointer.
        QTest::mousePress(canvas,Qt::LeftButton,Qt::ControlModifier,{600,400});QTest::mouseMove(canvas,{700,440});QTest::mouseRelease(canvas,Qt::LeftButton,Qt::ControlModifier,{700,440});
        QTRY_VERIFY_WITH_TIMEOUT(std::abs(canvas->property("mapBearing").toDouble()-35)<1e-6&&std::abs(canvas->property("mapPitch").toDouble()-44)<1e-6,3000);
        const double before=canvas->property("centerLongitude").toDouble();
        QTest::mousePress(canvas,Qt::LeftButton,{},{600,400});QTest::mouseMove(canvas,{500,400});QTest::mouseMove(canvas,{450,400});QTest::mouseRelease(canvas,Qt::LeftButton,{},{450,400});
        QTRY_VERIFY_WITH_TIMEOUT(canvas->property("centerLongitude").toDouble()>before,3000);
        // GPU rendering off ends 3D; the 3D city can still be chosen, and is all that OpenGL draws then.
        auto* gpu=window.findChild<QAction*>("mapGpuRendering");auto active=[&]{return canvas->property("gpuActive").toBool();};
        gpu->trigger();QVERIFY(!view->isChecked()&&view->isEnabled()&&!active());QTest::qWait(300);
        view->trigger();QVERIFY(view->isChecked()&&!gpu->isChecked()&&active());flatLayer->trigger();QTRY_VERIFY_WITH_TIMEOUT(!active(),3000);
        gpu->trigger();QVERIFY(active()&&view->isEnabled()&&!view->isChecked());QTRY_COMPARE_WITH_TIMEOUT(canvas->property("mapPitch").toDouble(),0.,3000);
        // 3D navigation along the only street, eastwards.
        flow->setEndpoint(true,{114.300,30.592});flow->setEndpoint(false,{114.308,30.592});flow->plan({114.300,30.592},{114.308,30.592});QTRY_VERIFY_WITH_TIMEOUT(!flow->busy()&&flow->state().route.size()>1,10000);
        auto* drive=window.findChild<ui::SimulatedDrive*>("simulatedDrive");auto* recenter=window.findChild<QPushButton*>("recenterVehicle");QVERIFY(drive&&recenter);
        auto* start=window.findChild<QPushButton*>("navigationStart");start->click();QVERIFY2(drive->active(),qPrintable(drive->lastError()));
        auto following=[&]{return canvas->property("navigationFollowing").toBool();};
        QVERIFY(view->isChecked()&&following()&&!recenter->isVisible()); // 3D by itself
        QTRY_VERIFY_WITH_TIMEOUT(drive->matchedPosition().has_value(),10000);QTest::qWait(2500);
        auto inPlace=[&]{return std::abs(canvas->property("dragHandleX").toDouble()-canvas->width()/2.)<1&&std::abs(canvas->property("dragHandleY").toDouble()-canvas->height()*ui::FollowCamera::kVehicleY)<1;};
        QVERIFY(inPlace());QVERIFY(std::abs(std::remainder(canvas->property("mapBearing").toDouble()-90,360.))<2); // the street runs east
        const double east=canvas->property("centerLongitude").toDouble();QTest::qWait(1500);QVERIFY(canvas->property("centerLongitude").toDouble()>east);
        if(!qEnvironmentVariableIsEmpty("P1_TEST_SHOTS"))layer->grabFramebuffer().save(qEnvironmentVariable("P1_TEST_SHOTS")+"/test-nav3d.png");
        // Dragging the vehicle: the map stands still and the true position is where the pointer is.
        const QPoint icon(qRound(canvas->property("dragHandleX").toDouble()),qRound(canvas->property("dragHandleY").toDouble())),target=icon+QPoint(-60,-110);
        QTest::mousePress(canvas,Qt::LeftButton,{},icon);QVERIFY(canvas->property("markerDragging").toBool());QTest::mouseMove(canvas,target);QTest::qWait(100);
        const auto centre=ui::mapProject({canvas->property("centerLongitude").toDouble(),canvas->property("centerLatitude").toDouble()});
        const QSizeF extent(canvas->property("viewWidthMetres").toDouble(),canvas->property("viewHeightMetres").toDouble());
        const MapCamera held3d{QRectF(centre-QPointF(extent.width()/2,extent.height()/2),extent),canvas->size(),canvas->property("mapPitch").toDouble(),canvas->property("mapBearing").toDouble()};
        QTest::mouseMove(canvas,target+QPoint(1,0));QTest::qWait(600);
        QCOMPARE(canvas->property("centerLongitude").toDouble(),ui::mapUnproject(centre).x());
        QVERIFY(QLineF(ui::mapProject({canvas->property("truthLongitude").toDouble(),canvas->property("truthLatitude").toDouble()}),held3d.ground(target+QPoint(1,0))).length()<1);
        QTest::mouseMove(canvas,icon);QTest::mouseRelease(canvas,Qt::LeftButton,{},icon);QVERIFY(following()&&canvas->property("truthOnRoute").toBool());QTest::qWait(1300);QVERIFY(inPlace());
        // Zooming keeps following, moving the map does not; the button returns.
        const double width=canvas->property("viewWidthMetres").toDouble();QVERIFY(QMetaObject::invokeMethod(window.findChild<QWidget*>("mapPage"),"zoomOut"));QTest::qWait(300);
        QVERIFY(following()&&canvas->property("viewWidthMetres").toDouble()>width*1.2);
        QTest::mousePress(canvas,Qt::LeftButton,{},{300,250});QTest::mouseMove(canvas,{400,300});QTest::mouseMove(canvas,{420,320});QTest::mouseRelease(canvas,Qt::LeftButton,{},{420,320});
        QVERIFY(!following()&&recenter->isVisible());const double held=canvas->property("mapBearing").toDouble();QTest::qWait(300);QCOMPARE(canvas->property("mapBearing").toDouble(),held);
        recenter->click();QVERIFY(following()&&!recenter->isVisible());QTest::qWait(1300);QVERIFY(inPlace());
        // Zoomed far out the camera still follows, on a flat map.
        zoom("zoomOut",9);QTest::qWait(1200);QVERIFY(following()&&inPlace()&&!shown());QVERIFY(pitch()<1);zoom("zoomIn",9);QTest::qWait(1200);QVERIFY(shown()&&inPlace());QVERIFY(std::abs(pitch()-54)<1);
        // Leaving 3D returns to the flat north-up map; stopping ends the follow.
        flatLayer->trigger();QVERIFY(!following()&&!recenter->isVisible());QTRY_COMPARE_WITH_TIMEOUT(canvas->property("mapPitch").toDouble(),0.,3000);
        view->trigger();QVERIFY(following());window.findChild<QPushButton*>("navigationStop")->click();QVERIFY(!following()&&!recenter->isVisible()&&view->isChecked());
        // Started while 3D is already on.
        start->click();QVERIFY(following());QTest::qWait(1200);QVERIFY(inPlace());
        // Switched off while driving: the next navigation stays flat, until 3D is chosen again.
        flatLayer->trigger();drive->stop();start->click();QVERIFY(drive->active()&&!following()&&!view->isChecked());
        view->trigger();QVERIFY(following());drive->stop();QVERIFY(!following());
        flatLayer->trigger();start->click();QVERIFY(following()&&view->isChecked()); // switched off without driving: no lasting choice
        drive->stop();gpu->trigger();start->click();QVERIFY(drive->active()&&!following()&&!view->isChecked());drive->stop(); // GPU rendering is off
        gpu->trigger(); // the choice is saved
    }
};
QTEST_MAIN(Buildings3DTests)
#include "Buildings3DTests.moc"
