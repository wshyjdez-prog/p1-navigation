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
    info_.trackMatching = info_.routeAlgorithms = false;
    info_.buildings3d = offer_.vectorTiles.has_value();
    if (offer_.vectorTiles) info_.buildings3dAttribution = offer_.vectorTiles->attribution;
    else info_.buildings3dLimitation = QStringLiteral("服务器需要更新后才能显示");
    info_.routeModes.clear();
    for (const auto& mode : offer_.routeModes) info_.routeModes.append(app::routeModeFromKey(mode));
    if (!offer_.routeModes.contains(app::routeModeKey(app::RouteMode::Fastest)))
        info_.routeModeLimitation = QStringLiteral("服务器需要更新后才能规划“时间最短”和“少红绿灯”");
    else if (!offer_.routeModes.contains(app::routeModeKey(app::RouteMode::FewerSignals)))
        info_.routeModeLimitation = QStringLiteral("服务器的地图没有红绿灯数据，不能规划“少红绿灯”");
    info_.limitation = QStringLiteral("在线地图暂不支持，下载离线地图后可用");
}

app::WorkflowResult RemoteMap::planRoute(const app::RoutePlanRequest& request, const Cancel& cancelled) const {
    ApiClient::Call call;
    call.path = QStringLiteral("/routes");
    call.jsonBody = protocol::routeQueryBody({offer_.package.id, request.start, request.end, app::routeModeKey(request.mode)});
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
    r.travelSeconds = route.estimatedSeconds.value_or(-1);
    r.signalJunctions = route.signalJunctions.value_or(-1);
    r.origin = request.start;
    r.destination = request.end;
    r.routeMode = request.mode;
    r.algorithm = route.algorithm;
    r.routeHandle = route.routeId;
    r.guidance = std::make_shared<const app::guidance::RouteGuidance>(guidanceOf(route));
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

QStringList RemoteMap::placeNames(QPointF origin, int limit, const Cancel& cancelled) const {
    ApiClient::Call call;
    call.path = QStringLiteral("/datasets/%1/pois/names").arg(offer_.package.id);
    call.jsonBody = protocol::placeNamesQueryBody(origin, limit);
    call.timeoutMs = kSearchTimeoutMs;
    QStringList names;
    QString problem;
    if (!protocol::parsePlaceNames(client_->request(call, cancelled), &names, &problem))
        throw std::runtime_error(("服务器返回的地名无法识别：" + problem).toStdString());
    return names;
}

protocol::VoiceReply RemoteMap::understand(const QStringList& heard, const app::VoiceSituation& s, const Cancel& cancelled) const {
    if (s.navigating && s.navigationHandle.isEmpty()) throw std::runtime_error("导航正在连接服务器，请稍后再说");
    ApiClient::Call call;
    call.path = QStringLiteral("/voice/commands");
    QStringList others;
    for (int i = 1; i < heard.size() && others.size() < protocol::kMaxVoiceAlternatives; ++i)
        if (heard[i].size() <= protocol::kMaxVoiceTextLength) others.append(heard[i]);
    call.jsonBody = protocol::voiceQueryBody({heard.value(0).left(protocol::kMaxVoiceTextLength), offer_.package.id, s.navigating ? s.navigationHandle : QString(), s.driving,
                                              s.position, s.start, s.destination, s.viewCenter, others});
    call.timeoutMs = kSearchTimeoutMs;
    protocol::VoiceReply reply;
    QString problem;
    if (!protocol::parseVoiceReply(client_->request(call, cancelled), &reply, &problem))
        throw std::runtime_error(("服务器的回答无法识别：" + problem).toStdString());
    return reply;
}

std::shared_ptr<ui::TileSource> RemoteMap::openTiles(const QString& cacheRoot, double density) const {
    return std::make_shared<RemoteTiles>(client_, offer_.package.id, *offer_.tiles, offer_.vectorTiles, cacheRoot, density);
}

std::unique_ptr<app::NavigationRun> RemoteMap::createNavigation(app::NavigationWorkflow* flow) const {
    return std::make_unique<RemoteNavigationRun>(client_->separate(), offer_.package.id, flow);
}

std::shared_ptr<ui::BuildingSource> RemoteMap::openBuildings(const QString& cacheRoot) const {
    if (!offer_.vectorTiles) return nullptr;
    const RemoteCache cache(*client_, offer_.package.id, offer_.tiles->revision, cacheRoot);
    return std::make_shared<RemoteBuildings>(cache, RemoteVectorTiles(client_, offer_.package.id, *offer_.vectorTiles, cache));
}

RemoteCache::RemoteCache(const ApiClient& client, const QString& datasetId, QString revision, const QString& cacheRoot) : revision_(std::move(revision)) {
    const QByteArray identity = (client.address() + QLatin1Char('\n') + datasetId).toUtf8();
    dataset_ = cacheRoot + QStringLiteral("/online/") + QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex().left(32));
    directory_ = dataset_ + QLatin1Char('/') + revision_;
}

void RemoteCache::prepare() const {
    if (!QDir().mkpath(directory_)) throw std::runtime_error("无法创建地图缓存目录，请检查目录权限和磁盘空间");
    for (const auto& old : QDir(dataset_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
        if (old.fileName() != revision_) QDir(old.absoluteFilePath()).removeRecursively();
}

namespace {
// 取一张瓦片。服务器准备中或繁忙时稍后再试；数据范围之外返回 false。
bool fetchTile(const ApiClient& client, ApiClient::Call call, const ApiClient::Cancel& cancelled, QByteArray* body) {
    call.timeoutMs = kTileTimeoutMs;
    call.background = true;
    const QDeadlineTimer patience(kBusyPatienceMs);
    while (true) {
        try {
            *body = client.request(call, cancelled);
            return true;
        } catch (const RemoteError& e) {
            if (e.code == QLatin1String("TILE_NOT_FOUND")) return false;
            if (e.code == QLatin1String("DATASET_CHANGED") || e.code == QLatin1String("DATASET_NOT_FOUND"))
                throw std::runtime_error("服务器上的地图已更新或删除，请在“离线地图”页重新打开");
            if (e.retryAfterMs <= 0 || patience.hasExpired()) throw;
            for (int waited = 0; waited < e.retryAfterMs && !cancelled->load(); waited += 50) QThread::msleep(50);
            if (cancelled->load()) throw std::runtime_error("已取消");
        }
    }
}

// 缓存写不进去不影响显示。
void keep(const QString& path, const QByteArray& bytes) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);
    if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size()) out.commit();
}
}  // namespace

RemoteVectorTiles::RemoteVectorTiles(std::shared_ptr<ApiClient> client, QString datasetId, protocol::VectorTileInfo info, const RemoteCache& cache)
    : client_(std::move(client)), datasetId_(std::move(datasetId)), directory_(cache.directory() + QStringLiteral("/vector-") + info.revision), info_(std::move(info)) {}

ui::TileContent RemoteVectorTiles::load(int z, int x, int y, const ApiClient::Cancel& cancelled) const {
    if (cancelled->load()) throw std::runtime_error("已取消");
    const QString path = QStringLiteral("%1/%2/%3/%4.mvt").arg(directory_).arg(z).arg(x).arg(y);
    if (QFile known(path); known.open(QIODevice::ReadOnly)) {
        try { return ui::decodeMapTile(z, x, y, known.readAll()); }
        catch (const std::exception&) {}  // 文件损坏：重新下载
    }
    ApiClient::Call call;
    call.path = QStringLiteral("/tiles/%1/%2/%3/%4.mvt").arg(datasetId_).arg(z).arg(x).arg(y);
    call.query.addQueryItem(QStringLiteral("v"), info_.revision);
    call.maxBytes = 16 * 1024 * 1024;
    QByteArray bytes;
    fetchTile(*client_, call, cancelled, &bytes);  // 范围之外：没有内容，同样记下来
    auto content = ui::decodeMapTile(z, x, y, bytes);
    keep(path, bytes);
    return content;
}

RemoteTiles::RemoteTiles(std::shared_ptr<ApiClient> client, QString datasetId, protocol::TileInfo info, std::optional<protocol::VectorTileInfo> vector, const QString& cacheRoot, double density)
    : TileSource(info.sizes.contains(qRound(ui::kTilePixels * density)) ? density : 1.0), client_(std::move(client)), datasetId_(std::move(datasetId)), info_(std::move(info)),
      cache_(*client_, datasetId_, info_.revision, cacheRoot) {
    if (vector) vector_.emplace(client_, datasetId_, *vector, cache_);
}

void RemoteTiles::prepare(const Cancel&) { cache_.prepare(); }

// 与 LocalTiles 的结果相同：先取覆盖视野的瓦片，再按同样的规则筛选。
QVector<ui::SceneLabel> RemoteTiles::sceneLabels(const QRectF& view, int z, const Cancel& cancelled) {
    if (!vector_) return {};
    const int level = std::clamp(z - ui::kLabelLevels, 0, ui::kAllLabelsZoom), last = (1 << level) - 1;
    const double side = ui::kTileWorldMetres / (1 << level);
    const auto index = [&](double metres) { return std::clamp(int(std::floor(metres / side)), 0, last); };
    const double half = ui::kTileWorldMetres / 2;
    QVector<ui::SceneLabel> found;
    for (int y = index(half - view.bottom()); y <= index(half - view.top()); ++y)
        for (int x = index(half + view.left()); x <= index(half + view.right()); ++x) {
            const quint64 key = quint64(level) << 58 | quint64(x) << 29 | quint64(y);
            if (!labels_.contains(key)) labels_.insert(key, new QVector<ui::SceneLabel>(vector_->load(level, x, y, cancelled).labels));
            for (const auto& l : *labels_.object(key))
                if (l.label.minZoom <= z && l.label.anchor.x() >= view.left() && l.label.anchor.x() <= view.right() && l.label.anchor.y() >= view.top() && l.label.anchor.y() <= view.bottom())
                    found.append(l);
        }
    std::sort(found.begin(), found.end(), [](const ui::SceneLabel& a, const ui::SceneLabel& b) { return ui::labelRanksBefore(a.label, b.label); });
    if (found.size() > ui::kMostSceneLabels) found.resize(ui::kMostSceneLabels);
    return found;
}

QString RemoteTiles::file(const ui::TileId& t) const {
    return QStringLiteral("%1/%2-%3%4/%5/%6/%7.png").arg(cache_.directory(), t.dark ? QStringLiteral("dark") : QStringLiteral("light")).arg(pixelSize())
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
    QByteArray png;
    QImage image;
    if (!fetchTile(*client_, call, cancelled, &png)) {
        // 数据范围之外：与本地底图一样只有底色。
        image = QImage(pixelSize(), pixelSize(), QImage::Format_RGB32);
        image.fill(ui::mapColors(tile.dark).land);
        remember(file(tile), image);
        return image;
    }
    if (!image.loadFromData(png, "PNG") || image.size() != QSize(pixelSize(), pixelSize()))
        throw std::runtime_error("服务器返回的地图图片无法识别");
    const QString path = file(tile);
    keep(path, png);
    remember(path, image);
    return image;
}

void RemoteTiles::trim() { ui::trimTileCache(cache_.directory(), kDiskLimit); }

}  // namespace p1::remote
