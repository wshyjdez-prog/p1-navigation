#include "SceneLabels.h"
#include <algorithm>
#include <cmath>
namespace p1::ui {
using renderer::MapCamera;
namespace {
constexpr double kWorld=40075016.68557849;
constexpr double kSmallest=.4;      // names farther away than this relative scale are left out
constexpr double kPictureScale=2;   // sharp when turned and on high-density screens
}
void SceneLabels::setLabels(QVector<SceneLabel> labels) {
    QHash<qint64,int> index;for(int i=0;i<labels.size();++i)index.insert(labels[i].label.id,i);
    QVector<Shown> kept;for(auto s:shown_){const auto it=index.constFind(labels_[s.index].label.id);if(it!=index.cend()){s.index=*it;kept.append(s);}}
    if(labels.isEmpty())pictures_.clear(); // ids belong to one map
    labels_=std::move(labels);shown_=std::move(kept);invalidate();
}
void SceneLabels::setColors(const MapColors& c) {
    if(c.label==colors_.label&&c.labelHalo==colors_.labelHalo&&c.waterLabel==colors_.waterLabel)return;
    colors_=c;pictures_.clear();
}
// Screen position of a name that is on screen and detailed enough for its distance.
bool SceneLabels::locate(const SceneLabel& label,const MapCamera& camera,QPointF& at) const {
    if(!buildings_&&!label.label.road&&label.label.kind==data::MapAreaKind::Building)return false;
    const auto p=camera.project(label.label.anchor);
    if(!p||!QRectF(QPointF(),camera.size).adjusted(-20,-10,20,10).contains(*p))return false;
    at=*p;const double scale=camera.pixelsPerMetreAt(label.label.anchor);
    return scale>=kSmallest*camera.pixelsPerMetre()&&std::log2(kWorld*scale/256)+.5>=label.label.minZoom;
}
double SceneLabels::angle(const SceneLabel& label,const MapCamera& camera,QPointF at,std::optional<double> before) const {
    if(!label.label.road||label.path.size()<2)return 0;
    // Same rule as in the tiles, applied to the road as it appears on the screen.
    QVector<QPointF> path;path.reserve(label.path.size());
    for(const auto& world:label.path)if(const auto p=camera.project(world))path.append({p->x(),-p->y()});
    double a=roadLabelAngle(path,{at.x(),-at.y()},label.label.name,1);
    // A road straight ahead is close to 90 degrees both ways: do not flip back and forth.
    if(before&&std::abs(a-*before)>90&&std::abs(a)>70)a+=a>0?-180:180;
    return a;
}
const QVector<PlacedAreaLabel>& SceneLabels::place(const MapCamera& camera,const QVector<QRectF>& blocked,double now) {
    placed_.clear();
    auto make=[&](const Shown& s,QPointF at){const auto& l=labels_[s.index].label;
        return PlacedAreaLabel{QRectF(at-QPointF(s.size.width()/2,s.size.height()/2),s.size),s.text,l.kind,l.id,l.road,s.angle};};
    if(now-placedAt_<kReplaceSeconds&&now>=placedAt_) {
        for(auto& s:shown_){QPointF at;if(!locate(labels_[s.index],camera,at))continue;
            s.angle=angle(labels_[s.index],camera,at,s.angle);placed_.append(make(s,at));}
        return placed_;
    }
    placedAt_=now;
    struct Candidate { int index; QPointF at; std::optional<double> before; };
    QHash<int,double> before;for(const auto& s:shown_)before.insert(s.index,s.angle);
    QVector<Candidate> candidates;
    for(int i=0;i<labels_.size();++i){QPointF at;if(!locate(labels_[i],camera,at))continue;
        const auto it=before.constFind(i);candidates.append({i,at,it==before.cend()?std::nullopt:std::optional<double>(*it)});}
    std::sort(candidates.begin(),candidates.end(),[&](const Candidate& a,const Candidate& b){
        if(a.before.has_value()!=b.before.has_value())return a.before.has_value();
        const auto &l=labels_[a.index].label,&r=labels_[b.index].label;
        if(l.road!=r.road)return l.road;
        if(l.clearance!=r.clearance)return l.clearance>r.clearance;
        return l.id<r.id;});
    shown_.clear();QHash<QString,QVector<QPointF>> names;
    for(const auto& c:candidates) {
        if(shown_.size()>=kMaxShown)break;
        const auto& label=labels_[c.index];auto& same=names[label.label.name];
        if(std::any_of(same.cbegin(),same.cend(),[&](QPointF p){return QLineF(p,c.at).length()<kSameNameRadiusPixels;}))continue;
        Shown s{c.index,{},{},angle(label,camera,c.at,c.before)};s.size=areaLabelSize(label.label,&s.text);if(s.text.isEmpty())continue;
        const auto placed=make(s,c.at);const auto bounds=placed.bounds();
        if(std::any_of(blocked.cbegin(),blocked.cend(),[&](const QRectF& r){return r.intersects(bounds);}))continue;
        if(std::any_of(placed_.cbegin(),placed_.cend(),[&](const PlacedAreaLabel& other){return labelBoxesOverlap(other.box,other.angleDeg,placed.box,placed.angleDeg);}))continue;
        same.append(c.at);shown_.append(s);placed_.append(placed);
    }
    return placed_;
}
void SceneLabels::paint(QPainter& p,const MapCamera& camera,const QVector<QRectF>& blocked,double now) {
    place(camera,blocked,now);
    p.save();p.setRenderHint(QPainter::SmoothPixmapTransform);
    for(const auto& l:placed_) {
        auto* picture=pictures_.object(l.id);
        if(!picture){picture=new QPixmap((l.box.size()*kPictureScale).toSize());picture->fill(Qt::transparent);
            {QPainter q(picture);q.scale(kPictureScale,kPictureScale);auto flat=l;flat.box.moveTopLeft({0,0});flat.angleDeg=0;paintAreaLabels(q,{flat},colors_);}
            pictures_.insert(l.id,picture);}
        const auto bounds=l.bounds();
        if(std::any_of(blocked.cbegin(),blocked.cend(),[&](const QRectF& r){return r.intersects(bounds);}))continue;
        const auto o=l.box.center();p.save();p.translate(o);p.rotate(l.angleDeg);
        p.drawPixmap(QRectF(-l.box.width()/2,-l.box.height()/2,l.box.width(),l.box.height()),*picture,QRectF(picture->rect()));p.restore();
    }
    p.restore();
}
}
