#include "ui/map/TilePyramid.h"
#include "ui/map/AreaLabels.h"
#include "ui/map/RoadStyle.h"
#include "ui/map/RouteSplit.h"
#include "ui/map/MapFrame.h"
#include "pal/linux/renderer/RoadPainter.h"
#include "ui/common/Theme.h"
#include "data/import/OsmImportParser.h"
#include "contracts/ImportedDataset.h"
#include <array>
#include <QtTest>
#include <QTemporaryDir>
#include <QDirIterator>
#include <QRandomGenerator>
#include <QSet>
using namespace p1;
namespace {
// Progressive frames precede the request's final (complete) frame.
bool done(const QSignalSpy& frames,int before){return frames.size()>before&&qvariant_cast<ui::PyramidStats>(frames.last()[2]).complete;}
// Frames may cover more than the request (overscan); cut out the requested view.
QImage visible(const QSignalSpy& frames,QRectF view,QSize size){return ui::reprojectMapFrame(qvariant_cast<QImage>(frames.last()[0]),frames.last()[1].toRectF(),view,size,Qt::magenta);}
}
class PyramidChecks:public QObject{
 Q_OBJECT
private slots:
 void areaRingsAndTiles(){
  // Imported through the real libosmium parser: a lake split over two outer
  // ways with an island, a building on the island, a road, an unclosed
  // landuse way, a multipolygon with a missing member and a POI on the island.
  QTemporaryDir dir;QVERIFY(dir.isValid());auto osmFile=dir.filePath("areas.osm");
  {QFile f(osmFile);QVERIFY(f.open(QIODevice::WriteOnly));f.write(R"(<osm version="0.6">
   <node id="1" lon="114.295" lat="30.585"/><node id="2" lon="114.315" lat="30.585"/>
   <node id="3" lon="114.315" lat="30.605"/><node id="4" lon="114.295" lat="30.605"/>
   <node id="5" lon="114.303" lat="30.593"/><node id="6" lon="114.307" lat="30.593"/>
   <node id="7" lon="114.307" lat="30.597"/><node id="8" lon="114.303" lat="30.597"/>
   <node id="9" lon="114.295" lat="30.59"/><node id="10" lon="114.315" lat="30.59"/>
   <node id="20" lon="114.305" lat="30.595"><tag k="amenity" v="restaurant"/><tag k="name" v="岛上餐厅"/></node>
   <way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/></way>
   <way id="11"><nd ref="1"/><nd ref="4"/><nd ref="3"/></way>
   <way id="12"><nd ref="5"/><nd ref="6"/><nd ref="7"/><nd ref="8"/><nd ref="5"/></way>
   <way id="13"><nd ref="5"/><nd ref="6"/><nd ref="7"/><nd ref="8"/><nd ref="5"/><tag k="building" v="yes"/></way>
   <way id="14"><nd ref="1"/><nd ref="2"/><tag k="landuse" v="grass"/></way>
   <way id="15"><nd ref="9"/><nd ref="10"/><tag k="highway" v="residential"/></way>
   <relation id="1"><member type="way" ref="11" role="outer"/><member type="way" ref="10" role="outer"/>
    <member type="way" ref="12" role="inner"/><tag k="type" v="multipolygon"/><tag k="natural" v="water"/></relation>
   <relation id="2"><member type="way" ref="999" role="outer"/><tag k="type" v="multipolygon"/><tag k="natural" v="water"/></relation>
  </osm>)");}
  const auto entry=data::OsmImportParser(dir.filePath("cache")).parse(osmFile,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
  QCOMPARE(entry.stats.pois,quint64(1));QCOMPARE(data::ImportedDataset(entry.cachePath).findPois("餐厅").size(),1);
  QVector<data::MapArea> areas;auto token=std::make_shared<std::atomic_bool>(false);
  auto stats=data::visitMapAreas(entry,{},[&](const auto&a){areas.append(a);},token);
  QCOMPARE(stats.emitted,quint64(2));QCOMPARE(stats.skipped,quint64(1));QCOMPARE(areas[0].kind,data::MapAreaKind::Water);QCOMPARE(areas[0].holes.size(),1);
  QCOMPARE(areas[1].kind,data::MapAreaKind::Building);
  data::OsmxDataset::Data source;source.info.datasetId="area-osmx";source.strings={"building","yes"};
  source.nodes={{1,30.59,114.3,0,0},{2,30.59,114.31,0,0},{3,30.6,114.31,0,0},{4,30.6,114.3,0,0}};
  data::OsmxWay building;building.id=20;building.refCount=5;building.tagCount=1;source.ways.append(building);source.wayNodes={0,1,2,3,0};source.wayTags={{0,1}};
  auto osmx=data::OsmxDataset::create(std::move(source));QVERIFY(osmx);app::ImportResult osmxEntry;osmxEntry.sourceFormat="osmx";
  QVector<data::MapArea> osmxAreas;auto osmxStats=data::visitMapAreas(osmxEntry,osmx,[&](const auto&a){osmxAreas.append(a);},{});
  QCOMPARE(osmxStats.emitted,quint64(1));QCOMPARE(osmxAreas[0].kind,data::MapAreaKind::Building);
  int roadCount=0;data::visitMapRoads(osmxEntry,osmx,[&](const auto&){++roadCount;},{});QCOMPARE(roadCount,0);
  token->store(true);QVERIFY_EXCEPTION_THROWN(data::visitMapAreas(entry,{},[](const auto&){},token),std::runtime_error);
  ui::TilePyramid pyramid(nullptr,dir.filePath("tiles"));pyramid.setDataset(entry,{});QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);
  auto center=ui::mapProject({114.305,30.595});QRectF view(center-QPointF(2000,2000),QSizeF(4000,4000));
  auto pixel=[&](const QImage& image,QPointF geo){auto p=ui::mapProject(geo);return image.pixelColor(qRound((p.x()-view.left())/view.width()*image.width()),qRound((view.bottom()-p.y())/view.height()*image.height()));};
  pyramid.request(view,{512,512},false);QTRY_VERIFY_WITH_TIMEOUT(done(frames,0),15000);auto light=visible(frames,view,{512,512});
  // The POI at the island centre is stored but never drawn: plain land here,
  // and plain building colour once the building level is visible.
  QCOMPARE(pixel(light,{114.305,30.595}),ui::mapColors(false).land);QCOMPARE(pixel(light,{114.30,30.595}),ui::mapColors(false).water);
  // A subpixel road is antialiased; its centre must brighten the water below.
  QVERIFY(pixel(light,{114.30,30.59}).red()>ui::mapColors(false).water.red()+20);
  int count=frames.size();pyramid.request(view,{1024,1024},true);QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),15000);auto dark=visible(frames,view,{1024,1024});
  QCOMPARE(pixel(dark,{114.305,30.595}),ui::mapColors(true).building);QCOMPARE(pixel(dark,{114.30,30.595}),ui::mapColors(true).water);
 }
 void retainedBaseMovesEveryRegionTogether(){
  const QColor land("#EEEEEE"),city("#2355CC"),other("#228844");
  QImage old(80,40,QImage::Format_ARGB32_Premultiplied);old.fill(land);
  {QPainter p(&old);p.fillRect(QRect(8,16,8,8),city);p.fillRect(QRect(56,16,8,8),other);}
  const auto moved=ui::reprojectMapFrame(old,{0,0,80,40},{20,0,80,40},{80,40},land);
  QCOMPARE(moved.pixelColor(40,20),other);
  QCOMPARE(moved.pixelColor(10,20),land);
  QCOMPARE(moved.pixelColor(60,20),land);
  const auto zoomed=ui::reprojectMapFrame(old,{0,0,80,40},{20,10,40,20},{80,40},land);
  QCOMPARE(zoomed.pixelColor(76,20),other);
  QCOMPARE(zoomed.pixelColor(10,20),land);
  // An uncovered view stays empty; no initial-region roads are synthesized.
  const auto empty=ui::reprojectMapFrame(old,{0,0,80,40},{200,0,80,40},{80,40},land);
  QCOMPARE(empty.pixelColor(40,20),land);
 }
 void junctionCasingsStayOutsideRoadInteriors(){
  for(bool dark:{false,true}) {
   const auto colors=ui::mapColors(dark);QVector<renderer::RoadStroke> roads;
   QPainterPath horizontal;horizontal.moveTo(20,90);horizontal.lineTo(180,90);
   QPainterPath north;north.moveTo(100,90);north.lineTo(100,20);
   QPainterPath south;south.moveTo(100,90);south.lineTo(100,160);
   roads={{horizontal,14,colors.road},{north,6,colors.road},{south,6,colors.road}};
   auto render=[&](bool legacy){QImage image(200,180,QImage::Format_ARGB32_Premultiplied);image.fill(colors.land);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);
    if(legacy)for(const auto& road:roads){p.setPen(QPen(colors.roadEdge,road.width+2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(road.path);p.setPen(QPen(road.fill,road.width,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(road.path);}
    else renderer::paintRoads(p,roads,colors.roadEdge);
    p.end();return image;};
   const auto before=render(true),after=render(false);
   QCOMPARE(after.pixelColor(103,90),colors.road);
   QVERIFY(before.pixelColor(103,90)!=after.pixelColor(103,90));
   // Preserve the outside road boundary and background.
   QCOMPARE(after.pixelColor(60,82),before.pixelColor(60,82));
   QCOMPARE(after.pixelColor(10,10),colors.land);
  }
 }
 void roadClassesAreDistinct(){
  // Every level: a higher class is never narrower, and widths follow the
  // ground scale once a road is wider than its schematic minimum.
  const double lat=30.6*std::acos(-1.)/180;auto resolution=[&](int z){return 40075016.68557849/(256*std::ldexp(1.,z))*std::cos(lat);};
  for(int z=5;z<=18;++z)for(int c=1;c<ui::kRoadClasses;++c)QVERIFY(ui::roadWidthPixels(c-1,z,resolution(z))>=ui::roadWidthPixels(c,z,resolution(z)));
  QVERIFY(ui::roadWidthPixels(0,13,resolution(13))>2*ui::roadWidthPixels(4,13,resolution(13)));
  QVERIFY(std::abs(ui::roadWidthPixels(2,18,resolution(18))*resolution(18)-12)<1e-9);
  const int first[]={0,5,8,10,11,12,15,16};for(int c=0;c<=ui::kPathClass;++c)QCOMPARE(ui::roadClassIndex(first[c]),c);
  // Street levels: main roads keep their colour, all other streets share one, so
  // there the width alone must tell the classes apart. A slip road is narrower than its main road.
  for(bool dark:{false,true}){const auto colors=ui::mapColors(dark);
   for(int c=0;c<ui::kRoadClasses;++c){
    QCOMPARE(ui::roadFill(colors,c,14),colors.roadClass[c]);QCOMPARE(ui::roadEdge(colors,c,14),colors.roadClassEdge[c]);
    const bool main=c<ui::kMainRoadClasses;for(int z=16;z<=18;++z){QCOMPARE(ui::roadFill(colors,c,z),main?colors.roadClass[c]:colors.roadStreet);QCOMPARE(ui::roadEdge(colors,c,z),main?colors.roadClassEdge[c]:colors.roadStreetEdge);}}
if(dark) QVERIFY(ui::roadFill(colors,5,15)!=colors.roadClass[5]&&ui::roadFill(colors,5,15)!=colors.roadStreet); // light: white on every level
   QCOMPARE(ui::roadFill(colors,ui::kPathClass,17),colors.roadPath);QCOMPARE(ui::roadEdge(colors,ui::kPathClass,17).alpha(),0);}
  for(int z=16;z<=18;++z)for(int c=2;c<=ui::kPathClass;++c)QVERIFY(ui::roadWidthPixels(c-1,z,resolution(z))>=1.14*ui::roadWidthPixels(c,z,resolution(z)));
  for(int z=8;z<=18;++z)QVERIFY(ui::roadWidthPixels(0,z,resolution(z),true)<.7*ui::roadWidthPixels(0,z,resolution(z)));
  // CIE Lab distance: main roads are told apart from each other and from the white
  // streets, and the route stands out from every road it can lie on.
  auto lab=[](const QColor& color){auto linear=[](double v){return v<=.04045?v/12.92:std::pow((v+.055)/1.055,2.4);};
   const double r=linear(color.redF()),g=linear(color.greenF()),b=linear(color.blueF());auto f=[](double v){return v>.008856?std::cbrt(v):7.787*v+16./116;};
   const double x=f((.4124*r+.3576*g+.1805*b)/.95047),y=f(.2126*r+.7152*g+.0722*b),z=f((.0193*r+.1192*g+.9505*b)/1.08883);
   return std::array<double,3>{116*y-16,500*(x-y),200*(y-z)};};
  auto distance=[&](const QColor& a,const QColor& b){const auto p=lab(a),q=lab(b);return std::hypot(p[0]-q[0],p[1]-q[1],p[2]-q[2]);};
  for(bool dark:{false,true}){const auto colors=ui::mapColors(dark);
   for(int c=0;c<ui::kRoadClasses;++c){
    if(c<=ui::kMainRoadClasses) for(int other=0;other<c;++other)QVERIFY2(distance(colors.roadClass[c],colors.roadClass[other])>=6.5,qPrintable(QString("%1 %2 %3").arg(dark).arg(c).arg(other)));
    QVERIFY(distance(colors.roadClass[c],colors.roadClassEdge[c])>=7);
    QVERIFY(distance(colors.roadStreet,colors.route)>=35);QVERIFY(distance(colors.roadStreet,colors.matched)>=35);QVERIFY(distance(colors.roadStreet,colors.roadPath)>=8);
    QVERIFY(distance(colors.roadClass[c],colors.route)>=35);QVERIFY(distance(colors.roadClass[c],colors.matched)>=35);}
   QVERIFY(distance(colors.route,colors.matched)>=35);
   for(int c=0;c<ui::kMainRoadClasses;++c)QVERIFY(colors.roadClass[c].hsvHue()>=30&&colors.roadClass[c].hsvHue()<=55);} // yellow family
 }
 void railwayBandsAgreeEverywhere(){
  const QRectF all(-1e5,-1e5,2e5,2e5);auto dark=[](const QPainterPath& p,QPointF at){for(const auto& line:p.toSubpathPolygons())for(int i=1;i<line.size();++i){
    const QLineF s(line[i-1],line[i]);const double t=QPointF::dotProduct(at-s.p1(),s.p2()-s.p1())/std::max(1e-12,s.length()*s.length());
    if(t>=0&&t<=1&&QLineF(s.pointAt(t),at).length()<1e-6)return true;}return false;};
  // Half the line is banded, the bands alternate, and the drawing direction or
  // a different split into ways changes nothing.
  const QVector<QPointF> line{{3,0},{100,50},{203,20}},back{{203,20},{100,50},{3,0}};
  const auto one=renderer::railBands(line,{},6,all),two=renderer::railBands(back,{},6,all);
  auto split=renderer::railBands({{3,0},{51.5,25}},{},6,all);split.addPath(renderer::railBands({{51.5,25},{100,50},{203,20}},{},6,all));
  // The neighbouring tile sees the same line 256 px further left.
  QVector<QPointF> moved;for(auto p:line)moved.append(p-QPointF(256,0));const auto next=renderer::railBands(moved,{256,0},6,all);
  int on=0,count=0;for(double x=3.31;x<203;x+=1.17){const QPointF at(x,x<=100?(x-3)*50/97:50-(x-100)*30/103);const bool d=dark(one,at);++count;on+=d;
   QCOMPARE(dark(two,at),d);QCOMPARE(dark(split,at),d);QCOMPARE(dark(next,at-QPointF(256,0)),d);}
  QVERIFY(on>count*.4&&on<count*.6);
  // Parallel tracks line up; only the visible part is built.
  const auto a=renderer::railBands({{0,0},{500,10}},{},8,all),b=renderer::railBands({{37,6.74},{500,16}},{},8,all);
  for(double x=40.3;x<490;x+=3.1)QCOMPARE(dark(b,{x,6.74+(x-37)*9.26/463}),dark(a,{x,x/50}));
  QVERIFY(renderer::railBands({{-1e7,5},{1e7,5}},{},6,QRectF(0,0,256,256)).elementCount()<120);
  QVERIFY(renderer::railBands({{5,5},{5,5}},{},6,all).isEmpty());
  // Every railway has its own symbol from the first level it appears on.
  using Style=renderer::RailStroke::Style;for(int z=10;z<=18;++z){
   QVERIFY(ui::railStyle(data::MapRailKind::Main,false,false,z).style==Style::Banded);QVERIFY(ui::railStyle(data::MapRailKind::Main,false,true,z).style==Style::Dashed);
   QVERIFY(ui::railStyle(data::MapRailKind::Urban,false,false,z).width<ui::railStyle(data::MapRailKind::Main,false,false,z).width);}
 }
 void railwaysReachTheTiles(){
  // OSM file -> import -> index -> tile. The elevated line crosses over the
  // road, the ground line under it, the tunnel is dashed, disused is absent.
  QTemporaryDir dir;QVERIFY(dir.isValid());const auto osmFile=dir.filePath("rail.osm");
  {QFile f(osmFile);QVERIFY(f.open(QIODevice::WriteOnly));QByteArray nodes,ways;int id=0;
   auto way=[&](double lat1,double lon1,double lat2,double lon2,const char* tags){for(auto [lat,lon]:{std::pair(lat1,lon1),std::pair(lat2,lon2)})
     nodes+=QString("<node id='%1' lat='%2' lon='%3'/>").arg(++id).arg(lat,0,'f',7).arg(lon,0,'f',7).toUtf8();
    ways+=QString("<way id='%1'><nd ref='%2'/><nd ref='%3'/>%4</way>").arg(100+id).arg(id-1).arg(id).arg(tags).toUtf8();};
   way(30.590,114.305,30.600,114.305,"<tag k='highway' v='primary'/>");
   way(30.598,114.300,30.598,114.310,"<tag k='railway' v='subway'/><tag k='bridge' v='yes'/>");
   way(30.596,114.300,30.596,114.310,"<tag k='railway' v='rail'/><tag k='name' v='京广线'/>");
   way(30.594,114.300,30.594,114.310,"<tag k='railway' v='subway'/><tag k='tunnel' v='yes'/>");
   way(30.592,114.300,30.592,114.310,"<tag k='railway' v='disused'/>");
   way(30.591,114.300,30.591,114.310,"<tag k='railway' v='rail'/><tag k='service' v='siding'/>");
   way(30.5905,114.300,30.5905,114.310,"<tag k='railway' v='rail'/><tag k='service' v='yard'/>");
   f.write("<osm version='0.6'>"+nodes+ways+"</osm>");}
  const auto entry=data::OsmImportParser(dir.filePath("cache")).parse(osmFile,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
  QCOMPARE(entry.stats.roads,quint64(1)); // never part of the road network
  QVector<data::MapRail> rails;data::visitMapRails(entry,{},[&](const auto& r){rails.append(r);},{});QCOMPARE(rails.size(),5);
  QVERIFY(rails[0].bridge&&!rails[0].tunnel&&rails[0].kind==data::MapRailKind::Urban&&rails[0].minZoom==12);
  QVERIFY(!rails[1].bridge&&rails[1].kind==data::MapRailKind::Main&&rails[1].minZoom==10);
  QVERIFY(rails[2].tunnel);QVERIFY(rails[3].service&&rails[3].minZoom==15);QVERIFY(rails[4].service&&rails[4].minZoom==16);
  ui::TilePyramid pyramid(nullptr,dir.filePath("tiles"));pyramid.setDataset(entry,{});QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);
  const auto center=ui::mapProject({114.305,30.595});const QSize size(512,512);const double span=40075016.68557849/std::ldexp(1.,16)*2;const QRectF view(center-QPointF(span/2,span/2),QSizeF(span,span));
  pyramid.request(view,size,false);QTRY_VERIFY_WITH_TIMEOUT(done(frames,0),15000);const auto image=visible(frames,view,size);const auto colors=ui::mapColors(false);
  auto near=[](QColor a,QColor b){return std::abs(a.red()-b.red())+std::abs(a.green()-b.green())+std::abs(a.blue()-b.blue())<40;};
  auto row=[&](double lat){const auto p=ui::mapProject({114.305,lat});return int((view.bottom()-p.y())/view.height()*size.height());};
  // How many pixels of a horizontal band around the line show a colour, off the road.
  auto count=[&](double lat,QColor color){int n=0;for(int y=row(lat)-3;y<=row(lat)+3;++y)for(int x=60;x<220;++x)n+=near(image.pixelColor(x,y),color);return n;};
  QVERIFY(count(30.596,colors.rail)>150&&count(30.596,colors.railGap)>40);QVERIFY(count(30.598,colors.rail)>120);
  QVERIFY(count(30.594,colors.rail)<40);QCOMPARE(count(30.592,colors.rail),0);
  bool dashed=false;for(int x=60;x<220;++x)for(int y=row(30.594)-2;y<=row(30.594)+2;++y)dashed|=!near(image.pixelColor(x,y),colors.land);QVERIFY(dashed);
  // On the road (x = 256): the ground line is covered, the bridge is not.
  auto onRoad=[&](double lat){int n=0;for(int y=row(lat)-3;y<=row(lat)+3;++y)for(int x=254;x<=257;++x)n+=!near(image.pixelColor(x,y),colors.roadClass[2]);return n;}; // a primary road keeps its colour
  QCOMPARE(onRoad(30.596),0);QVERIFY(onRoad(30.598)>4);
 }
 void roadNamesFollowTheRoad(){
  // World y points up, screen y down: a road rising to the right reads upwards.
  const QVector<QPointF> rising{{0,0},{1000,1000}};const QString name="测试大道";
  QCOMPARE(ui::roadLabelAngle(rising,{500,500},name,1),-45.);
  QCOMPARE(ui::roadLabelAngle({{1000,1000},{0,0}},{500,500},name,1),-45.); // never upside down
  QCOMPARE(ui::roadLabelAngle({{0,0},{1000,0}},{500,0},name,1),0.);
  QCOMPARE(ui::roadLabelAngle({{0,0},{0,1000}},{0,500},name,1),90.);
  // A right-angle bend under the name keeps it horizontal; far away it does not matter.
  QCOMPARE(ui::roadLabelAngle({{0,0},{500,500},{1000,0}},{500,500},name,1),0.);
  QCOMPARE(ui::roadLabelAngle({{0,0},{500,500},{1000,0}},{250,250},name,1),-45.);
  QCOMPARE(ui::roadLabelAngle({},{0,0},name,1),0.);
  // Diagonal neighbours whose bounds overlap but whose boxes do not.
  const QRectF a(0,0,80,16),b(30,-30,80,16);
  QVERIFY(ui::labelBoxesOverlap(a,0,b.translated(0,20),0));QVERIFY(ui::labelBoxesOverlap(a,-45,a,45));
  QVERIFY(!ui::labelBoxesOverlap(a,-45,a.translated(20,20),-45));QVERIFY(ui::labelBoxesOverlap(a,-45,a.translated(8,8),-45));
 }
 void rotatedPlacementIsWindowIndependent(){
  QRandomGenerator random(20261222);QVector<ui::AreaLabelCandidate> all;
  for(int i=0;i<900;++i){ui::AreaLabel l;l.id=i+1;l.road=random.bounded(2)==0;l.clearance=random.bounded(1000);l.name=QString("R%1").arg(QString(random.bounded(1,30),QChar('x')));
   all.append({l,QPointF(random.bounded(2048),random.bounded(2048)),l.road?random.bounded(180)-89.:0.});}
  auto ids=[](const QVector<ui::PlacedAreaLabel>& placed,QRectF window){QSet<qint64> out;for(const auto& p:placed)if(p.bounds().intersects(window))out.insert(p.id);return out;};
  const auto full=ui::placeAreaLabels(all);QVERIFY(!full.isEmpty());const qreal margin=ui::areaLabelQueryMarginPixels();
  for(QRectF window:{QRectF(768,768,256,256),QRectF(0,0,256,256),QRectF(1536,1024,256,256)}){
   QVector<ui::AreaLabelCandidate> local;for(const auto& c:all)if(window.adjusted(-margin,-margin,margin,margin).contains(c.pixel))local.append(c);
   QCOMPARE(ids(ui::placeAreaLabels(local),window),ids(full,window));
  }
  for(int i=0;i<full.size();++i)for(int j=i+1;j<full.size();++j)QVERIFY(!ui::labelBoxesOverlap(full[i].box,full[i].angleDeg,full[j].box,full[j].angleDeg));
 }
 void routeSplitsAtTheVehicle(){
  // 1000 m east, 200 m north, then back west on the parallel... and a street driven twice.
  const double lat=30.59,m=1/(111320*std::cos(lat*std::acos(-1.)/180));auto at=[&](double x){return QPointF(114.3+x*m,lat);};
  const QVector<QPointF> twice{at(0),at(1000),at(0)};
  auto first=ui::splitRoute(twice,at(400),1600);QVERIFY(first);QCOMPARE(first->segment,0);QVERIFY(QLineF(first->point,at(400)).length()<1e-9);
  auto second=ui::splitRoute(twice,at(400),400);QVERIFY(second);QCOMPARE(second->segment,1);QVERIFY(QLineF(second->point,at(400)).length()<1e-9);
  auto begin=ui::splitRoute(twice,at(0),2000);QVERIFY(begin);QCOMPARE(begin->segment,0);
  auto end=ui::splitRoute(twice,at(0),0);QVERIFY(end);QCOMPARE(end->segment,1);
  // What is left to draw starts at the vehicle; the driven part is gone.
  QCOMPARE(ui::routeAhead(twice,*first),(QVector<QPointF>{first->point,at(1000),at(0)}));QCOMPARE(ui::routeAhead(twice,*second),(QVector<QPointF>{second->point,at(0)}));
  // Beside the road: the split stays on the route.
  auto beside=ui::splitRoute(twice,at(400)+QPointF(0,.0001),1600);QVERIFY(beside);QVERIFY(std::abs(beside->point.y()-lat)<1e-12);
  QVERIFY(!ui::splitRoute({at(0)},at(0),0));QVERIFY(!ui::splitRoute(twice,at(0),std::nan("")));
 }
 void areaLabelAnchorsStayInside(){
  // U shape: the bounding-box centre and the centroid fall into the notch.
  const QVector<QPointF> u{{0,0},{300,0},{300,300},{200,300},{200,100},{100,100},{100,300},{0,300},{0,0}};
  auto [p,d]=ui::poleOfInaccessibility(u,{});
  const bool inArm=(p.x()<100||p.x()>200||p.y()<100)&&p.x()>0&&p.x()<300&&p.y()>0&&p.y()<300;
  // Corner of the base bar and an arm: clearance sqrt(2)*41.4 = 58.6.
  QVERIFY2(inArm&&d>55&&d<=58.6,qPrintable(QString("%1,%2 d=%3").arg(p.x()).arg(p.y()).arg(d)));
  // A centred hole pushes the anchor into the remaining ring.
  const QVector<QPointF> square{{0,0},{400,0},{400,400},{0,400},{0,0}},hole{{100,100},{300,100},{300,300},{100,300},{100,100}};
  auto [q,e]=ui::poleOfInaccessibility(square,{hole});
  QVERIFY(!(q.x()>100&&q.x()<300&&q.y()>100&&q.y()<300));QVERIFY(e>55&&e<=58.6); // ring corner, same geometry as above
  QVERIFY(!ui::makeAreaLabel(data::MapAreaKind::Water,8,"  ",square,{}));
  auto named=ui::makeAreaLabel(data::MapAreaKind::Water,8," East  Lake ",square,{});QVERIFY(named);QCOMPARE(named->name,QString("East Lake"));
 }
 void areaLabelLevels(){
  using K=data::MapAreaKind;
  // Clearance needed for 10 px at z: 10*world/(256*2^z) metres.
  const double world=40075016.68557849;auto needed=[&](int z){return 10*world/(256*std::ldexp(1.,z));};
  QCOMPARE(ui::areaLabelMinZoom(K::Water,8,needed(12)*1.01),12);
  QCOMPARE(ui::areaLabelMinZoom(K::Water,8,needed(12)*0.99),13);
  QCOMPARE(ui::areaLabelMinZoom(K::Water,8,needed(3)),8);   // kind floor
  QCOMPARE(ui::areaLabelMinZoom(K::Building,15,needed(10)),16); // building names two levels later
  QCOMPARE(ui::areaLabelMinZoom(K::Green,10,needed(18)*0.5),-1); // never large enough
  QCOMPARE(ui::areaLabelMinZoom(K::Landuse,11,0),-1);
  int last=0;for(double c:{20.,80.,320.,1280.,5120.}){int z=ui::areaLabelMinZoom(K::Water,0,c);QVERIFY(z>=0);if(last)QVERIFY(z<=last);last=z;}
 }
 void strictPlacementIsWindowIndependent(){
  QRandomGenerator random(20261111);QVector<ui::AreaLabelCandidate> all;
  for(int i=0;i<900;++i){ui::AreaLabel l;l.id=i+1;l.kind=data::MapAreaKind(random.bounded(4));l.road=random.bounded(3)==0;l.clearance=random.bounded(1000);
   l.name=QString("Area %1").arg(QString(random.bounded(1,30),QChar('x')));all.append({l,QPointF(random.bounded(2048),random.bounded(2048))});}
  auto ids=[](const QVector<ui::PlacedAreaLabel>& placed,QRectF window){QSet<qint64> out;for(const auto& p:placed)if(p.box.intersects(window))out.insert(p.id);return out;};
  const auto full=ui::placeAreaLabels(all);QVERIFY(!full.isEmpty());
  const qreal margin=ui::areaLabelQueryMarginPixels();
  for(QRectF window:{QRectF(768,768,256,256),QRectF(0,0,256,256),QRectF(1536,1024,256,256)}){
   QVector<ui::AreaLabelCandidate> local;for(const auto& c:all)if(window.adjusted(-margin,-margin,margin,margin).contains(c.pixel))local.append(c);
   QCOMPARE(ids(ui::placeAreaLabels(local),window),ids(full,window));
  }
  QHash<qint64,QString> names;for(const auto& c:all)names.insert(c.label.id,c.label.name);
  for(int i=0;i<full.size();++i)for(int j=i+1;j<full.size();++j){QVERIFY(!full[i].box.intersects(full[j].box));
   if(names[full[i].id]==names[full[j].id])QVERIFY(QLineF(full[i].box.center(),full[j].box.center()).length()>=ui::kSameNameRadiusPixels);}
 }
 void sameNameRoadsMerge(){
  // A street split into ways: the longest way wins, nearby repeats are dropped,
  // a repeat beyond the merge radius stays, other names are unaffected.
  auto road=[](qint64 id,QString name,double length,QPointF pixel){ui::AreaLabel l;l.id=id;l.road=true;l.name=name;l.clearance=length;return ui::AreaLabelCandidate{l,pixel};};
  const auto placed=ui::placeAreaLabels({road(1,"Main St",200,{100,100}),road(2,"Main St",200,{200,100}),road(3,"Main St",400,{330,100}),
   road(4,"Main St",300,{330+ui::kSameNameRadiusPixels+20,100}),road(5,"Side Rd",50,{230,160})});
  QSet<qint64> ids;for(const auto& p:placed)ids.insert(p.id);
  QCOMPARE(ids,(QSet<qint64>{3,4,5}));
  // makeRoadLabel anchors at half the length, not at the middle vertex.
  auto label=ui::makeRoadLabel(12,"  Main  St ",{{0,0},{10,0},{20,0},{100,0}});QVERIFY(label);
  QCOMPARE(label->anchor,QPointF(50,0));QCOMPARE(label->minZoom,ui::kRoadLabelMinZoom);QCOMPARE(label->name,QString("Main St"));QVERIFY(label->road);
  QVERIFY(!ui::makeRoadLabel(12,"",{{0,0},{1,0}}));QCOMPARE(ui::makeRoadLabel(17,"x",{{0,0},{1,0}})->minZoom,17);
 }
 void areaNamesFollowLevels(){
  // A named square lake whose centre sits exactly on a z13 tile column border.
  const double world=40075016.68557849,step=world/8192;const double lat=30.595;
  const double border=-world/2+std::floor((ui::mapProject({114.3,lat}).x()+world/2)/step)*step;
  const double lon=std::round(ui::mapUnproject({border,ui::mapProject({114.3,lat}).y()}).x()*1e7)/1e7;
  QTemporaryDir dir;QVERIFY(dir.isValid());auto osmFile=dir.filePath("lake.osm");
  {QFile f(osmFile);QVERIFY(f.open(QIODevice::WriteOnly));auto n=[](int id,double x,double y){return QString("<node id=\"%1\" lon=\"%2\" lat=\"%3\"/>").arg(id).arg(x,0,'f',7).arg(y,0,'f',7);};
   f.write(QString("<osm version=\"0.6\">%1%2%3%4<way id=\"1\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/><nd ref=\"4\"/><nd ref=\"1\"/><tag k=\"natural\" v=\"water\"/><tag k=\"name\" v=\"East Lake\"/></way></osm>")
    .arg(n(1,lon-.01,lat-.009),n(2,lon+.01,lat-.009),n(3,lon+.01,lat+.009),n(4,lon-.01,lat+.009)).toUtf8());}
  const auto entry=data::OsmImportParser(dir.filePath("cache")).parse(osmFile,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
  ui::TilePyramid pyramid(nullptr,dir.filePath("tiles"));pyramid.setDataset(entry,{});QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);
  const auto centre=ui::mapProject({lon,lat});
  auto render=[&](double width){int count=frames.size();QRectF view(centre-QPointF(width/2,width/2),QSizeF(width,width));pyramid.request(view,{512,512},false);
   [&]{QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),20000);}();return std::make_pair(visible(frames,view,{512,512}),qvariant_cast<ui::PyramidStats>(frames.last()[2]));};
  const auto water=ui::mapColors(false).water;const int waterSum=water.red()+water.green()+water.blue();
  auto ink=[&](const QImage& image,QRect r){int n=0;for(int y=r.top();y<=r.bottom();++y)for(int x=r.left();x<=r.right();++x){auto c=image.pixelColor(x,y);if(c.red()+c.green()+c.blue()<waterSum-150)++n;}return n;};
  auto [low,lowStats]=render(50000);QCOMPARE(lowStats.zoom,10);QCOMPARE(ink(low,QRect(236,246,40,20)),0);
  auto [mid,midStats]=render(12000);QCOMPARE(midStats.zoom,12);QVERIFY(ink(mid,QRect(226,248,60,16))>15);
  // Border crossing: both halves of the name are present around x=256.
  auto [seam,seamStats]=render(6000);QCOMPARE(seamStats.zoom,13);
  QVERIFY2(ink(seam,QRect(236,248,18,16))>5&&ink(seam,QRect(258,248,18,16))>5,qPrintable(QString("%1/%2").arg(ink(seam,QRect(236,248,18,16))).arg(ink(seam,QRect(258,248,18,16)))));
 }
 void splitStreetShowsOneName(){
  // Three consecutive ways of one street (200 m, 200 m, 400 m): at z16 their
  // midpoints are < 256 px apart, so only the longest way's name is drawn.
  const double lat=30.595,lon0=114.30;const double m=1.0/(111320*std::cos(lat*std::acos(-1.)/180));
  QTemporaryDir dir;QVERIFY(dir.isValid());auto osmFile=dir.filePath("street.osm");
  {QFile f(osmFile);QVERIFY(f.open(QIODevice::WriteOnly));QString xml="<osm version=\"0.6\">";const double xs[]={0,200,400,800};
   for(int i=0;i<4;++i)xml+=QString("<node id=\"%1\" lon=\"%2\" lat=\"%3\"/>").arg(i+1).arg(lon0+xs[i]*m,0,'f',7).arg(lat,0,'f',7);
   for(int i=0;i<3;++i)xml+=QString("<way id=\"%1\"><nd ref=\"%1\"/><nd ref=\"%2\"/><tag k=\"highway\" v=\"residential\"/><tag k=\"name\" v=\"Main Street\"/></way>").arg(i+1).arg(i+2);
   f.write((xml+"</osm>").toUtf8());}
  const auto entry=data::OsmImportParser(dir.filePath("cache")).parse(osmFile,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
  ui::TilePyramid pyramid(nullptr,dir.filePath("tiles"));pyramid.setDataset(entry,{});QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);
  const auto a=ui::mapProject({lon0,lat}),b=ui::mapProject({lon0+800*m,lat});const QPointF centre=(a+b)/2;const double width=1000;
  QRectF view(centre-QPointF(width/2,width/2),QSizeF(width,width));pyramid.request(view,{512,512},false);QTRY_VERIFY_WITH_TIMEOUT(done(frames,0),20000);
  const auto image=visible(frames,view,{512,512});QCOMPARE(qvariant_cast<ui::PyramidStats>(frames.last()[2]).zoom,16);
  auto at=[&](double metres){auto p=ui::mapProject({lon0+metres*m,lat});return QPoint(qRound((p.x()-view.left())/view.width()*512),qRound((view.bottom()-p.y())/view.height()*512));};
  auto ink=[&](QPoint c){int n=0;for(int y=c.y()-8;y<=c.y()+8;++y)for(int x=c.x()-20;x<=c.x()+20;++x){auto q=image.pixelColor(x,y);if(q.red()+q.green()+q.blue()<450)++n;}return n;};
  QVERIFY2(ink(at(600))>15,qPrintable(QString::number(ink(at(600)))));QCOMPARE(ink(at(100)),0);QCOMPARE(ink(at(300)),0);
 }
 void panEdgesAreCovered(){
  // A lake covering the whole neighbourhood: any uncovered pixel shows land.
  const double lat=30.595,lon=114.30;
  QTemporaryDir dir;QVERIFY(dir.isValid());auto osmFile=dir.filePath("lake.osm");
  {QFile f(osmFile);QVERIFY(f.open(QIODevice::WriteOnly));auto n=[](int id,double x,double y){return QString("<node id=\"%1\" lon=\"%2\" lat=\"%3\"/>").arg(id).arg(x,0,'f',7).arg(y,0,'f',7);};
   f.write(QString("<osm version=\"0.6\">%1%2%3%4<way id=\"1\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/><nd ref=\"4\"/><nd ref=\"1\"/><tag k=\"natural\" v=\"water\"/></way></osm>")
    .arg(n(1,lon-.08,lat-.06),n(2,lon+.08,lat-.06),n(3,lon+.08,lat+.06),n(4,lon-.08,lat+.06)).toUtf8());}
  const auto entry=data::OsmImportParser(dir.filePath("cache")).parse(osmFile,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
  ui::TilePyramid pyramid(nullptr,dir.filePath("tiles"));pyramid.setDataset(entry,{});QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);
  const QSize size(512,512);const auto centre=ui::mapProject({lon,lat});QRectF view(centre-QPointF(1500,1500),QSizeF(3000,3000));
  pyramid.request(view,size,false);QTRY_VERIFY_WITH_TIMEOUT(done(frames,0),20000);QCOMPARE(qvariant_cast<ui::PyramidStats>(frames.last()[2]).zoom,14);
  const auto water=ui::mapColors(false).water;
  for(QRectF next:{view.translated(.4*view.width(),0),QRectF(view.center()-QPointF(1875,1875),QSizeF(3750,3750))}){
   const int before=frames.size();pyramid.request(next,size,false);QTRY_VERIFY_WITH_TIMEOUT(frames.size()>before,20000);
   const auto first=qvariant_cast<ui::PyramidStats>(frames[before][2]);QCOMPARE(first.blank,0);
   const auto image=ui::reprojectMapFrame(qvariant_cast<QImage>(frames[before][0]),frames[before][1].toRectF(),next,size,Qt::magenta);
   for(QPoint p:{QPoint(3,3),QPoint(508,3),QPoint(3,508),QPoint(508,508),QPoint(256,256)})QCOMPARE(image.pixelColor(p),water);
   QTRY_VERIFY_WITH_TIMEOUT(done(frames,before),20000);view=next;
  }
 }
 void clarityRendersDenserTiles(){
  // Same view at low and high clarity: tiles are 256 vs 512 px, the level is
  // unchanged and a name keeps its on-screen width (styles scale with density).
  const double lat=30.595,lon=114.30;
  QTemporaryDir dir;QVERIFY(dir.isValid());auto osmFile=dir.filePath("lake.osm");
  {QFile f(osmFile);QVERIFY(f.open(QIODevice::WriteOnly));auto n=[](int id,double x,double y){return QString("<node id=\"%1\" lon=\"%2\" lat=\"%3\"/>").arg(id).arg(x,0,'f',7).arg(y,0,'f',7);};
   f.write(QString("<osm version=\"0.6\">%1%2%3%4<way id=\"1\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/><nd ref=\"4\"/><nd ref=\"1\"/><tag k=\"natural\" v=\"water\"/><tag k=\"name\" v=\"East Lake\"/></way></osm>")
    .arg(n(1,lon-.01,lat-.009),n(2,lon+.01,lat-.009),n(3,lon+.01,lat+.009),n(4,lon-.01,lat+.009)).toUtf8());}
  const auto entry=data::OsmImportParser(dir.filePath("cache")).parse(osmFile,{},{},{});QVERIFY2(entry.ok,qPrintable(entry.error));
  ui::TilePyramid pyramid(nullptr,dir.filePath("tiles"));pyramid.setDataset(entry,{});QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);
  QCOMPARE(pyramid.clarity(),ui::MapClarity::Low);
  const auto centre=ui::mapProject({lon,lat});const QRectF view(centre-QPointF(6000,6000),QSizeF(12000,12000));const QSize size(512,512);
  const int waterSum=[]{auto w=ui::mapColors(false).water;return w.red()+w.green()+w.blue();}();
  auto inkWidth=[&](const QImage& image){int left=9999,right=-1;for(int y=236;y<=276;++y)for(int x=176;x<=336;++x){auto c=image.pixelColor(x,y);if(c.red()+c.green()+c.blue()<waterSum-150){left=std::min(left,x);right=std::max(right,x);}}return right-left;};
  pyramid.request(view,size,false);QTRY_VERIFY_WITH_TIMEOUT(done(frames,0),20000);
  const int lowZoom=qvariant_cast<ui::PyramidStats>(frames.last()[2]).zoom;const int lowWidth=inkWidth(visible(frames,view,size));QVERIFY(lowWidth>20);
  int count=frames.size();pyramid.setClarity(ui::MapClarity::High);QCOMPARE(pyramid.clarity(),ui::MapClarity::High);
  QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),20000);
  QCOMPARE(qvariant_cast<ui::PyramidStats>(frames.last()[2]).zoom,lowZoom);
  const int highWidth=inkWidth(visible(frames,view,size));QVERIFY2(std::abs(highWidth-lowWidth)<=lowWidth/4,qPrintable(QString("%1/%2").arg(lowWidth).arg(highWidth)));
  int high=0,low=0;QDirIterator it(dir.filePath("tiles"),{"*.png"},QDir::Files,QDirIterator::Subdirectories);
  while(it.hasNext()){const auto path=it.next();const QImage tile(path);if(path.contains("-d512/")){QCOMPARE(tile.size(),QSize(512,512));++high;}else if(path.contains("-d256/")){QCOMPARE(tile.size(),QSize(256,256));++low;}}
  QVERIFY(high>0&&low>0);
  QCOMPARE(ui::clarityDensity(ui::MapClarity::Medium),1.5);
 }
 void movingViewDoesNotStopTheIndex(){
  // Navigation keeps asking for new areas while the index of a new map is built.
  data::OsmxDataset::Data source;source.info.datasetId="moving";source.strings={"highway","residential"};const int ways=30000;
  for(int i=0;i<ways;++i){const double lat=30.5+(i/200)*.001,lon=114.3+(i%200)*.001;
   source.nodes.append({qint64(2*i+1),lat,lon,0,0});source.nodes.append({qint64(2*i+2),lat,lon+.0009,0,0});
   data::OsmxWay w;w.id=i+1;w.refFirst=2*i;w.refCount=2;w.tagFirst=i;w.tagCount=1;source.ways.append(w);source.wayNodes.append(2*i);source.wayNodes.append(2*i+1);source.wayTags.append({0,1});}
  const auto osmx=data::OsmxDataset::create(std::move(source));QVERIFY(osmx);app::ImportResult entry;entry.sourceFormat="osmx";entry.datasetId="moving";
  QTemporaryDir dir;ui::TilePyramid pyramid(nullptr,dir.path());pyramid.setDataset(entry,osmx);const auto index=pyramid.cacheDirectory(entry)+"/xyz-v6-rail/geometry.sqlite";
  const auto c=ui::mapProject({114.35,30.55});QElapsedTimer timer;timer.start();int requests=0;
  while(!QFile::exists(index)&&timer.elapsed()<15000){pyramid.request(QRectF(c.x()+requests,c.y(),800,500),{800,500},false,false);++requests;QTest::qWait(10);}
  QVERIFY2(QFile::exists(index),qPrintable(QString("%1 requests").arg(requests)));QVERIFY2(requests>3,"the build must take longer than a few requests");
  QSignalSpy frames(&pyramid,&ui::TilePyramid::frameReady);pyramid.request(QRectF(c.x(),c.y(),800,500),{800,500},false,false);
  QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty()&&qvariant_cast<ui::PyramidStats>(frames.last()[2]).complete,10000);
 }
 void coordinates(){for(auto geo:{QPointF(114.3,30.5),QPointF(-120,-45),QPointF(0,0)}){auto p=ui::mapUnproject(ui::mapProject(geo));QVERIFY(QLineF(p,geo).length()<1e-9);}}
 void tiles(){
  QTemporaryDir dir;QVERIFY(dir.isValid());
  data::OsmxDataset::Data d;d.info.datasetId="fixture";d.nodes={{1,30.59,114.3,0,0},{2,30.6,114.31,0,0}};
  data::OsmxWay w;w.id=1;w.refCount=2;w.attributes.roadClass=data::RoadClass::Residential;d.ways.append(w);d.wayNodes={0,1};auto ds=data::OsmxDataset::create(std::move(d));QVERIFY(ds);
  app::ImportResult entry;entry.datasetId="fixture";entry.sourceSha256="fixture";entry.sourceFormat="osmx";entry.cachePath="fixture";
  auto center=ui::mapProject({114.305,30.595});QRectF view(center-QPointF(1000,1000),QSizeF(2000,2000));
  ui::TilePyramid tiles(nullptr,dir.path());QSignalSpy frames(&tiles,&ui::TilePyramid::frameReady);QSignalSpy statuses(&tiles,&ui::TilePyramid::statusChanged);
  tiles.setDataset(entry,ds);tiles.request(view,{512,512},false);
  QTRY_VERIFY_WITH_TIMEOUT(done(frames,0),15000);auto stats=qvariant_cast<ui::PyramidStats>(frames.last()[2]);QVERIFY(stats.tiles>0);QVERIFY(stats.zoom>10);
  auto light=visible(frames,view,{512,512});QVERIFY(!light.isNull());
  int count=frames.count();tiles.request(view,{512,512},false);QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),15000);
  stats=qvariant_cast<ui::PyramidStats>(frames.last()[2]);QCOMPARE(stats.hits,stats.tiles);
  count=frames.count();auto detail=QRectF(center-QPointF(500,500),QSizeF(1000,1000));tiles.request(detail,{512,512},false);
  QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),15000);
  QVERIFY(qvariant_cast<ui::PyramidStats>(frames[count][2]).parents>0);
  count=frames.count();tiles.request(view,{512,512},true);QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),15000);QVERIFY(visible(frames,view,{512,512})!=light);
  count=frames.count();auto latest=view.translated(4000,0);tiles.request(view,{512,512},false);tiles.request(latest,{512,512},false);
  QTRY_VERIFY_WITH_TIMEOUT(done(frames,count),15000);QVERIFY(frames.last()[1].toRectF().contains(latest));QVERIFY(QLineF(frames.last()[1].toRectF().center(),latest.center()).length()<1e-6);
  QDirIterator it(dir.path(),{"*.png"},QDir::Files,QDirIterator::Subdirectories);QVERIFY(it.hasNext());
  // A new provider must read persistent tiles without re-rasterizing them.
  ui::TilePyramid reopened(nullptr,dir.path());QSignalSpy restored(&reopened,&ui::TilePyramid::frameReady);
  reopened.setDataset(entry,ds);reopened.request(latest,{512,512},false);
  QTRY_VERIFY_WITH_TIMEOUT(done(restored,0),15000);
  auto persisted=qvariant_cast<ui::PyramidStats>(restored.last()[2]);QCOMPARE(persisted.hits,persisted.tiles);
 }
};
QTEST_MAIN(PyramidChecks)
#include "TilePyramidTests.moc"
