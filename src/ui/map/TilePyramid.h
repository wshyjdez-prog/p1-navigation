#pragma once
#include "SceneLabels.h"
#include "TileSource.h"
#include "contracts/MapGeometry.h"
#include <QImage>
#include <QObject>
#include <QRectF>
#include <QSize>
#include <QThreadPool>
#include <QFutureWatcher>
#include <functional>
namespace p1::ui {
// Web Mercator world coordinates, in metres. Routing retains its own projection.
QPointF mapProject(QPointF geo);
QPointF mapUnproject(QPointF metres);
// Area names are baked into each XYZ tile (DEC-20261111-1-area-labels-01).
// complete: the last frame of a request; earlier ones are progressive.
// blank: tiles in the visible view left without any image in this frame.
struct PyramidStats { int zoom=0, tiles=0, hits=0, parents=0, roads=0, blank=0; bool complete=false; };
// Map clarity = tile render density. Tiles keep their XYZ level and logical
// 256 px layout but are rasterised at 256/384/512 px (1x/1.5x/2x), so the
// screen shrinks a detailed tile instead of enlarging a coarse one. Text and
// line sizes stay the same on screen; generation and cache cost grow by d^2.
enum class MapClarity { Low, Medium, High };
double clarityDensity(MapClarity clarity);
// Edge loading (DEC-20261111-1-edge-loading-01): frames cover 256 px beyond
// each edge of the request, coarse z-2 tiles fill gaps first and frames are
// republished progressively. frameReady's view is the area the image covers.
class TileBackend;
class TilePyramid final:public QObject {
    Q_OBJECT
public:
    explicit TilePyramid(QObject* parent=nullptr,QString cacheRoot={});
    ~TilePyramid() override;
    void setDataset(const app::ImportResult&,std::shared_ptr<const data::OsmxDataset>);
    // Any other source, for example a map server. Called again when the clarity changes.
    using SourceFactory=std::function<std::shared_ptr<TileSource>(const QString& cacheRoot,double density)>;
    void setSource(SourceFactory open);
    // Back to "no map": cancels running work; request() does nothing until setDataset().
    void clearDataset();
    QString cacheRoot() const {return root_;}
    // Disk cache directory of a dataset (tiles and geometry index). Depends on the
    // dataset file's modification time, so ask before the file is deleted.
    QString cacheDirectory(const app::ImportResult&) const;
    // Deletes such a directory after the worker's current task, off the GUI thread.
    void discardCache(const QString& directory);
    // names=false: tiles without names (tilted view); labelsReady() delivers them instead.
    void request(QRectF worldView,QSize size,bool dark,bool names=true);
    static QString preparingText() {return QStringLiteral("正在准备分级地图…");}
    static constexpr int kOverscan=256; // pixels a frame covers beyond the request
    // Switches the raster namespace; the geometry index is reused.
    void setClarity(MapClarity clarity);
    MapClarity clarity() const { return clarity_; }
signals:
    void frameReady(QImage image,QRectF view,p1::ui::PyramidStats stats);
    void labelsReady(QVector<p1::ui::SceneLabel> labels);
    void statusChanged(QString text);
private:
    void start();
    QThreadPool pool_;
    std::shared_ptr<TileBackend> backend_;
    QString root_;
    MapClarity clarity_=MapClarity::Low;
    SourceFactory open_;
    QFutureWatcher<QString>* watcher_=nullptr;
    std::shared_ptr<std::atomic_bool> cancel_;
    QRectF view_;QSize size_;bool dark_=false,names_=true,pending_=false;
    quint64 generation_=0;
};
}
Q_DECLARE_METATYPE(p1::ui::PyramidStats)
