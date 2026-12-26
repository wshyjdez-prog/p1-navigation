#pragma once
// 地图画面中底图以外的内容：路线、端点、车辆、兴趣点、选点标记、比例尺等。
// GPU 与 CPU 两种绘制共用；浮层控件（卡片、按钮）见 MapOverlays。
#include "app/MapDataSource.h"
#include "app/NavigationWorkflow.h"
#include "contracts/NavigationTypes.h"
#include "pal/linux/renderer/LinuxRenderer.h"
#include "pal/linux/renderer/MapCamera.h"
#include "ui/common/Theme.h"
#include "ui/map/FollowCamera.h"
#include "ui/map/RouteSplit.h"
#include "ui/map/SceneLabels.h"

#include <QImage>
#include <QPainter>

#include <memory>
#include <optional>

namespace p1::ui {
// One simulated GPS fix for drawing; age 0 = newest, 1 = oldest kept.
struct GpsDot { QPointF geo; double accuracyM = 0; double age = 0; bool latest = false; };
// The user's own location from the 定位 button (GeoClue2 or IP lookup).
struct UserFix { QPointF geo; double accuracyM = 0; bool ip = false; };
// 路线比较时的另一条路线。
struct RouteLook { QVector<QPointF> points; QColor colour; QString label; };
// 路线上标注了车道数的一段，已投影到世界坐标。
struct RoadSurface { QVector<QPointF> world; int lanes = 0; };

// Everything a map picture shows apart from the base tiles.
struct MapContent {
    app::WorkflowResult state;
    std::shared_ptr<const app::MapDataSource> map;
    MapColors colors;
    Colors ui;                             // 界面配色的副本：CPU 绘制在工作线程
    bool dark = false;
    std::optional<QPointF> start, end;
    QString endName;                       // 显示在旗标上方；空则不显示
    QVector<QPair<QPointF, QString>> pois;
    int selectedPoi = -1;
    QVector<QPointF> track;
    std::optional<contracts::NavigationSnapshot> navigation;
    bool showGps = false;                  // GPS 点、模拟真实位置与图例
    QVector<GpsDot> gps;
    std::optional<QPointF> truth;
    bool realGps = false;
    std::optional<UserFix> mine;
    bool startIsMine = false;
    std::optional<RouteSplit> driven;
    std::optional<VehiclePose> vehicle;    // 3D navigation: the smoothly moving icon
    std::optional<QColor> routeColour;     // 空则用 colors.route
    QString routeLabel;                    // 路线气泡；空则不显示
    QVector<RouteLook> others;             // 其他路线方案
    QVector<RoadSurface> surfaces;         // 3D 导航：前方路面
    std::optional<QPointF> picking;        // 选点时旗标在屏幕上的位置
    QVector<QRectF> covered;               // 被卡片盖住的屏幕区域
};

struct Prepared { renderer::RenderResult render; double totalMs = 0; QImage tile; QString tileKey; };

// Map pin of a search result: round head with a hole, tapering to a tip.
constexpr double kPoiPinHeadY = 20;

// 起终点、我的位置和车辆标记；vehicleScreen 返回车辆在屏幕上的位置（没有导航时不变）。
QVector<renderer::MapMarker> sceneMarkers(const MapContent& c, const renderer::MapCamera& camera, std::optional<QPointF>& vehicleScreen);
// CPU rendering of one frame (worker thread).
Prepared drawFrame(const MapContent& c, quint64 roadsRevision, QRectF view, QSize size, const QImage& cache, const QString& key,
                   const QImage& previousTile, const QString& previousTileKey, const QImage& pyramidBase, QRectF pyramidView);
// GPU rendering: base map, routes, markers and foreground for the current view.
// A tilted view already has its ground and buildings below.
void paintMap(QPainter& p, const MapContent& c, const QImage& base, QRectF baseView, const renderer::MapCamera& camera, SceneLabels& labels, double now);
}  // namespace p1::ui
