#include "remote/RemoteMap.h"

#include "app/NavigationWorkflow.h"
#include "app/RoutePlanning.h"
#include "remote/RemoteNavigationRun.h"
#include "ui/common/MapColors.h"
#include "ui/map/LocalTiles.h"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QThread>

#include <cmath>

namespace p1::remote {
namespace {
constexpr int kSearchTimeoutMs = 15000, kTileTimeoutMs = 20000, kRouteTimeoutMs = 65000;  // docs/server-api.md 1.4 节
constexpr int kBusyPatienceMs = 60000;  // 服务器准备底图或繁忙时，最多等这么久再报错
constexpr qint64 kDiskLimit = 2LL * 1024 * 1024 * 1024;

data::OsmxBounds around(QPointF center, double metres) {
    const double dy = metres / 111195.08, dx = dy / std::max(0.05, std::cos(center.y() * std::acos(-1.) / 180));
    return {center.y() - dy, center.x() - dx, center.y() + dy, center.x() + dx, true};
}
}  // namespace

RemoteMap::RemoteMap(std::shared_ptr<ApiClient> client, protocol::DatasetOffer offer, QPointF center)
    : client_(std::move(client)), offer_(std::move(offer)) {
    info_.name = offer_.package.name;
    info_.version = offer_.package.id + QLatin1Char('/') + offer_.tiles->revision;
    info_.initialView = around(center, 1000);
    info_.attribution = (offer_.package.attribution.isEmpty() ? QStringLiteral("© OpenStreetMap contributors") : offer_.package.attribution)
                        + QStringLiteral(" · 在线地图：") + info_.name;
    info_.trackMatching = info_.routeAlgorithms = info_.buildings3d = false;
    info_.limitation = QStringLiteral("在线地图暂不支持，下载离线地图后可用");
}

app::WorkflowResult RemoteMap::planRoute(const app::RoutePlanRequest& request, const Cancel& cancelled) const {
    ApiClient::Call call;
    call.path = QStringLiteral("/routes");
    call.jsonBody = protocol::routeQueryBody({offer_.package.id, request.start, request.end, request.mode == app::RouteMode::Driving});
    call.timeoutMs = kRouteTimeoutMs;
    call.maxBytes = 32 * 1024 * 1024;
    protocol::RouteResult route;
    QString problem;
    if (!protocol::parseRoute(client_->request(call, cancelled), &route, &problem))
        throw std::runtime_error(("服务器返回的路线无法识别：" + problem).toStdString());
    app::WorkflowResult r;
    r.ok = true;
    r.route = route.polyline;
    r.distanceM = route.distanceMeters;
    r.origin = request.start;
    r.destination = request.end;
    r.routeMode = request.mode;
    r.algorithm = route.algorithm;
    r.routeHandle = route.routeId;
    r.count = int(route.polyline.size()) - 1;
    r.message = QStringLiteral("%1 · 路线 %2 m · 由服务器计算").arg(app::routeModeName(request.mode)).arg(r.distanceM, 0, 'f', 1);
    for (const auto& w : route.warnings) {
        if (w.code == QLatin1String("PASSES_PRIVATE_ACCESS")) r.notice = w.message;
        if (w.code == QLatin1String("REDUCED_DETAIL")) r.tiered = true;
        r.message += QStringLiteral("；注意：") + w.message;
    }
    return r;
}

QVector<data::PoiHit> RemoteMap::searchPlaces(const QString& text, QPointF origin, int limit, const Cancel& cancelled) const {
    ApiClient::Call call;
    call.path = QStringLiteral("/datasets/%1/pois/search").arg(offer_.package.id);
    call.jsonBody = protocol::poiQueryBody({text, {}, origin, limit});
    call.timeoutMs = kSearchTimeoutMs;
    QVector<protocol::Poi> pois;
    QString problem;
    if (!protocol::parsePois(client_->request(call, cancelled), &pois, nullptr, &problem))
        throw std::runtime_error(("服务器返回的搜索结果无法识别：" + problem).toStdString());
    QVector<data::PoiHit> hits;
    for (const auto& p : pois) {
        data::PoiHit hit;
        hit.poi = data::OsmPoi{p.id.section(QLatin1Char(':'), 0, 0).toInt(), p.id.section(QLatin1Char(':'), 1).toLongLong(),
                               p.at.y(), p.at.x(), p.category, p.kind, p.name, {}};
        hit.distanceM = p.distanceMeters.value_or(data::poiDistanceMeters(origin.y(), origin.x(), p.at.y(), p.at.x()));
        hits.append(hit);
    }
    return hits;
}

protocol::VoiceReply RemoteMap::understand(const QString& text, const app::VoiceSituation& s, const Cancel& cancelled) const {
    if (s.navigating && s.navigationHandle.isEmpty()) throw std::runtime_error("导航正在连接服务器，请稍后再说");
    ApiClient::Call call;
    call.path = QStringLiteral("/voice/commands");
    call.jsonBody = protocol::voiceQueryBody({text.left(protocol::kMaxVoiceTextLength), offer_.package.id, s.navigating ? s.navigationHandle : QString(), s.driving,
                                              s.position, s.start, s.destination, s.viewCenter});
    call.timeoutMs = kSearchTimeoutMs;
    protocol::VoiceReply reply;
    QString problem;
    if (!protocol::parseVoiceReply(client_->request(call, cancelled), &reply, &problem))
        throw std::runtime_error(("服务器的回答无法识别：" + problem).toStdString());
    return reply;
}

std::shared_ptr<ui::TileSource> RemoteMap::openTiles(const QString& cacheRoot, double density) const {
    return std::make_shared<RemoteTiles>(client_, offer_.package.id, *offer_.tiles, cacheRoot, density);
}

std::unique_ptr<app::NavigationRun> RemoteMap::createNavigation(app::NavigationWorkflow* flow) const {
    return std::make_unique<RemoteNavigationRun>(client_->separate(), offer_.package.id, flow);
}

RemoteTiles::RemoteTiles(std::shared_ptr<ApiClient> client, QString datasetId, protocol::TileInfo info, const QString& cacheRoot, double density)
    : TileSource(info.sizes.contains(qRound(ui::kTilePixels * density)) ? density : 1.0), client_(std::move(client)), datasetId_(std::move(datasetId)), info_(std::move(info)) {
    const QByteArray identity = (client_->address() + QLatin1Char('\n') + datasetId_).toUtf8();
    datasetDirectory_ = cacheRoot + QStringLiteral("/online/") + QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(32));
    directory_ = datasetDirectory_ + QLatin1Char('/') + info_.revision;
}

void RemoteTiles::prepare(const Cancel&) {
    if (!QDir().mkpath(directory_)) throw std::runtime_error("无法创建地图缓存目录，请检查目录权限和磁盘空间");
    // 同一服务器、同一城市的旧版本瓦片不会再用到。
    for (const auto& old : QDir(datasetDirectory_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
        if (old.fileName() != info_.revision) QDir(old.absoluteFilePath()).removeRecursively();
}

QString RemoteTiles::file(const ui::TileId& t) const {
    return QStringLiteral("%1/%2-%3%4/%5/%6/%7.png").arg(directory_, t.dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(pixelSize())
        .arg(t.names ? QString() : QStringLiteral("-plain")).arg(t.z).arg(t.x).arg(t.y);
}

void RemoteTiles::remember(const QString& file, const QImage& image) {
    const std::lock_guard<std::mutex> lock(lock_);
    memory_.insert(file, new QImage(image), int(image.sizeInBytes() / 1024));
}

QImage RemoteTiles::cached(const ui::TileId& tile) {
    const QString path = file(tile);
    {
        const std::lock_guard<std::mutex> lock(lock_);
        if (const auto* image = memory_.object(path)) return *image;
    }
    const QImage image(path);
    if (image.size() != QSize(pixelSize(), pixelSize())) return {};
    remember(path, image);
    return image;
}

QImage RemoteTiles::load(const ui::TileId& tile, const Cancel& cancelled) {
    if (cancelled->load()) throw std::runtime_error("已取消");
    if (const QImage known = cached(tile); !known.isNull()) return known;
    ApiClient::Call call;
    call.path = QStringLiteral("/tiles/%1/%2/%3/%4.png").arg(datasetId_).arg(tile.z).arg(tile.x).arg(tile.y);
    call.query.addQueryItem(QStringLiteral("theme"), tile.dark ? QStringLiteral("dark") : QStringLiteral("light"));
    call.query.addQueryItem(QStringLiteral("size"), QString::number(pixelSize()));
    call.query.addQueryItem(QStringLiteral("names"), tile.names ? QStringLiteral("true") : QStringLiteral("false"));
    call.query.addQueryItem(QStringLiteral("v"), info_.revision);
    call.timeoutMs = kTileTimeoutMs;
    call.background = true;
    const QDeadlineTimer patience(kBusyPatienceMs);
    QByteArray png;
    QImage image;
    while (true) {
        try {
            png = client_->request(call, cancelled);
            if (!image.loadFromData(png, "PNG") || image.size() != QSize(pixelSize(), pixelSize()))
                throw std::runtime_error("服务器返回的地图图片无法识别");
            break;
        } catch (const RemoteError& e) {
            if (e.code == QLatin1String("TILE_NOT_FOUND")) {
                // 数据范围之外：与本地底图一样只有底色。
                image = QImage(pixelSize(), pixelSize(), QImage::Format_RGB32);
                image.fill(ui::mapColors(tile.dark).land);
                remember(file(tile), image);
                return image;
            }
            if (e.code == QLatin1String("DATASET_CHANGED") || e.code == QLatin1String("DATASET_NOT_FOUND"))
                throw std::runtime_error("服务器上的地图已更新或删除，请在“离线地图”页重新打开");
            if (e.retryAfterMs <= 0 || patience.hasExpired()) throw;
            for (int waited = 0; waited < e.retryAfterMs && !cancelled->load(); waited += 50) QThread::msleep(50);
            if (cancelled->load()) throw std::runtime_error("已取消");
        }
    }
    const QString path = file(tile);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    // 缓存写不进去不影响显示。
    if (out.open(QIODevice::WriteOnly) && out.write(png) == png.size()) out.commit();
    remember(path, image);
    return image;
}

void RemoteTiles::trim() { ui::trimTileCache(directory_, kDiskLimit); }

}  // namespace p1::remote
