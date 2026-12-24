#pragma once
#include "AreaLabels.h"
#include "pal/linux/renderer/MapCamera.h"
#include <QCache>
#include <QHash>
#include <QPixmap>

namespace p1::ui {
// A name with the geometry of its road, for placing it on the screen.
struct SceneLabel { AreaLabel label; QVector<QPointF> path; };
constexpr int kMostSceneLabels=1500; // in one view; dense cities have thousands

// Names of the tilted map. They are placed on the screen instead of in the
// tiles, so they stay upright and equally large however the map is turned.
// Which names are shown is decided at most every kReplaceSeconds; in between
// they only move along, and names already shown keep their place (no flicker).
class SceneLabels {
public:
    static constexpr double kReplaceSeconds=.5;
    static constexpr int kMaxShown=60;
    void setLabels(QVector<SceneLabel> labels); // names shown before stay where they are
    void clear() {setLabels({});}
    void invalidate() {placedAt_=-1e9;}
    // Off while navigating: they crowd the roads and sit at the foot of tall buildings.
    void setBuildingNames(bool on) {if(on!=buildings_){buildings_=on;shown_.clear();invalidate();}}
    void setColors(const MapColors& colors);
    // blocked: screen areas that stay free of names. now: seconds of a steady clock.
    const QVector<PlacedAreaLabel>& place(const renderer::MapCamera& camera,const QVector<QRectF>& blocked,double now);
    void paint(QPainter& painter,const renderer::MapCamera& camera,const QVector<QRectF>& blocked,double now);
private:
    struct Shown { int index; QString text; QSizeF size; double angle; };
    bool locate(const SceneLabel& label,const renderer::MapCamera& camera,QPointF& at) const;
    double angle(const SceneLabel& label,const renderer::MapCamera& camera,QPointF at,std::optional<double> before) const;
    QVector<SceneLabel> labels_;QVector<Shown> shown_;QVector<PlacedAreaLabel> placed_;
    double placedAt_=-1e9;MapColors colors_;QCache<qint64,QPixmap> pictures_{400};bool buildings_=true;
};
}
