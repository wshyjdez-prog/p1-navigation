#include "server/MapServer.h"

#include "app/RoutePlanning.h"
#include "app/guidance/RouteGuidance.h"
#include "app/voice/VoiceInterpreter.h"
#include "app/voice/VoiceSound.h"
#include "contracts/ImportedDataset.h"
#include "protocol/Protocol.h"
#include "server/DatasetCatalog.h"
#include "server/NavigationSessions.h"
#include "server/OnlineMaps.h"
#include "server/PlannedRoutes.h"
#include "ui/map/MapVectorTile.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QJsonDocument>
#include <QJsonObject>

#include <boost/asio/ip/address.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <mutex>
#include <unordered_map>

#include <unistd.h>

namespace p1::server {
using protocol::ErrorCode;
namespace {

// 每个来源地址一个令牌桶。
class RateLimiter {
public:
    explicit RateLimiter(double perSecond) : rate_(perSecond), burst_(std::max(1.0, perSecond * 2)) {}
    bool allow(const std::string& key) {
        if (rate_ <= 0) return true;
        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(mutex_);
        if (buckets_.size() > 4096) {
            // 已经回满的桶与新桶等价，可以丢弃，避免大量地址占用内存。
            for (auto it = buckets_.begin(); it != buckets_.end();)
                it = std::chrono::duration<double>(now - it->second.at).count() * rate_ >= burst_ ? buckets_.erase(it) : std::next(it);
            if (buckets_.size() > 4096) return false;
        }
        auto [it, added] = buckets_.try_emplace(key, Bucket{burst_, now});
        auto& bucket = it->second;
        bucket.tokens = std::min(burst_, bucket.tokens + std::chrono::duration<double>(now - bucket.at).count() * rate_);
        bucket.at = now;
        if (bucket.tokens < 1) return false;
        bucket.tokens -= 1;
        return true;
    }
private:
    struct Bucket { double tokens; std::chrono::steady_clock::time_point at; };
    double rate_, burst_;
    std::mutex mutex_;
    std::unordered_map<std::string, Bucket> buckets_;
};

QByteArray digest(const QByteArray& text) { return QCryptographicHash::hash(text, QCryptographicHash::Sha256); }
// 比较摘要，耗时与内容无关。
bool sameDigest(const QByteArray& a, const QByteArray& b) {
    unsigned char difference = a.size() == b.size() ? 0 : 1;
    for (qsizetype i = 0; i < std::min(a.size(), b.size()); ++i) difference |= static_cast<unsigned char>(a[i] ^ b[i]);
    return difference == 0;
}

bool isLoopback(const std::string& address) {
    boost::system::error_code ec;
    const auto parsed = boost::asio::ip::make_address(address, ec);
    return !ec && parsed.is_loopback();
}

// 没有令牌时只接受指向本机的 Host，防止网页借域名解析访问本机服务。
bool localHostHeader(std::string_view host) {
    std::string name(host);
    if (!name.empty() && name.front() == '[') name = name.substr(1, name.find(']') == std::string::npos ? std::string::npos : name.find(']') - 1);
    else name = name.substr(0, name.find(':'));
    return name == "localhost" || isLoopback(name);
}

struct ByteRange { std::uint64_t first, last; };
enum class RangeResult { Whole, Partial, Unsatisfiable };
// 只支持单段；写法不认识或有多段时按标准忽略，返回整个文件。
RangeResult parseRange(std::string_view header, std::uint64_t size, ByteRange* range) {
    constexpr std::string_view unit = "bytes=";
    if (header.substr(0, unit.size()) != unit) return RangeResult::Whole;
    header.remove_prefix(unit.size());
    const auto dash = header.find('-');
    if (dash == std::string_view::npos) return RangeResult::Whole;
    auto number = [](std::string_view text) -> std::optional<std::uint64_t> {
        if (text.empty() || text.size() > 18 || !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); })) return std::nullopt;
        return std::stoull(std::string(text));
    };
    const auto left = header.substr(0, dash), right = header.substr(dash + 1);
    const auto first = number(left), last = number(right);
    if (left.empty()) {
        if (!last) return RangeResult::Whole;
        if (*last == 0) return RangeResult::Unsatisfiable;
        *range = {size - std::min(size, *last), size - 1};
        return RangeResult::Partial;
    }
    if (!first || (!right.empty() && (!last || *last < *first))) return RangeResult::Whole;
    if (*first >= size) return RangeResult::Unsatisfiable;
    *range = {*first, last ? std::min(*last, size - 1) : size - 1};
    return RangeResult::Partial;
}

bool etagMatches(std::string_view header, const std::string& etag) {
    if (header == "*") return true;
    while (!header.empty()) {
        const auto comma = header.find(',');
        auto item = header.substr(0, comma);
        while (!item.empty() && item.front() == ' ') item.remove_prefix(1);
        while (!item.empty() && item.back() == ' ') item.remove_suffix(1);
        if (item.substr(0, 2) == "W/") item.remove_prefix(2);
        if (item == etag) return true;
        if (comma == std::string_view::npos) break;
        header.remove_prefix(comma + 1);
    }
    return false;
}

HttpResponse error(ErrorCode code, const QString& message, const std::string& requestId, std::string route = "-") {
    HttpResponse r;
    r.status = protocol::httpStatus(code);
    r.body = protocol::errorBody(code, message, QString::fromStdString(requestId)).toStdString();
    r.headers.emplace_back("Cache-Control", "no-store");
    if (protocol::retryable(code) && code != ErrorCode::Internal) r.headers.emplace_back("Retry-After", code == ErrorCode::RateLimited || code == ErrorCode::MapPreparing ? "1" : "5");
    if (code == ErrorCode::Unauthorized) r.headers.emplace_back("WWW-Authenticate", "Bearer");
    r.route = std::move(route);
    return r;
}

}  // namespace

std::optional<QString> configurationProblem(const MapServerOptions& options) {
    boost::system::error_code ec;
    boost::asio::ip::make_address(options.http.address, ec);
    if (ec) return QStringLiteral("监听地址必须是 IP 地址，例如 127.0.0.1 或 0.0.0.0");
    if (!options.token.isEmpty() && options.token.size() < protocol::kMinTokenLength)
        return QStringLiteral("环境变量 P1_SERVER_TOKEN 少于 %1 个字符，请换成更长的随机值").arg(protocol::kMinTokenLength);
    if (std::any_of(options.token.begin(), options.token.end(), [](char c) { return c <= ' ' || c > '~'; }))
        return QStringLiteral("环境变量 P1_SERVER_TOKEN 只能包含可见的 ASCII 字符，不能有空格或换行");
    if (options.token.isEmpty() && !isLoopback(options.http.address))
        return QStringLiteral("监听本机以外的地址必须先设置环境变量 P1_SERVER_TOKEN");
    return std::nullopt;
}

struct MapServer::Impl {
    explicit Impl(MapServerOptions o)
        : options(std::move(o)), tokenDigest(options.token.isEmpty() ? QByteArray() : digest(options.token)),
          limiter(options.requestsPerSecond), tileLimiter(options.tilesPerSecond),
          catalog(options.dataDirectory, [this](const QString& text) { write("数据 " + text.toStdString()); }),
          maps(catalog, cacheRoot(options), [this](const QString& text) { write("数据 " + text.toStdString()); }),
          sessions(options.sessions, [this](const protocol::RouteQuery& query, const NavigationSessions::Cancel& cancelled) { return plan(query, cancelled); }) {}

    // 单独的子目录：清理时不会碰到其他程序的缓存。
    static QString cacheRoot(const MapServerOptions& o) {
        const QString base = o.cacheDirectory.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::CacheLocation) : o.cacheDirectory;
        return base + QStringLiteral("/server-tiles");
    }

    void write(const std::string& line) const {
        if (options.log) options.log(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString() + " " + line);
    }
    bool authorized(const HttpRequest& request) const {
        if (tokenDigest.isEmpty()) return true;
        constexpr std::string_view scheme = "bearer ";
        const auto value = request.header("authorization");
        if (value.size() <= scheme.size()) return false;
        for (std::size_t i = 0; i < scheme.size(); ++i)
            if (std::tolower(static_cast<unsigned char>(value[i])) != scheme[i]) return false;
        const auto token = value.substr(scheme.size());
        return sameDigest(digest(QByteArray(token.data(), qsizetype(token.size()))), tokenDigest);
    }

    std::optional<HttpResponse> admit(const HttpRequest& request);
    HttpResponse handle(const HttpRequest& request);
    HttpResponse health(const HttpRequest& request);
    HttpResponse datasets(const HttpRequest& request);
    HttpResponse datasetFile(const HttpRequest& request, const std::string& id);
    HttpResponse datasetDelta(const HttpRequest& request, const std::string& id, const std::string& base);
    HttpResponse sendFile(const HttpRequest& request, int fd, const DatasetCatalog::File& source, const char* contentType);
    HttpResponse tile(const HttpRequest& request);
    HttpResponse placesByAddress(const HttpRequest& request, const QString& id);
    HttpResponse placesByBody(const HttpRequest& request, const QString& id);
    HttpResponse placeNames(const HttpRequest& request, const QString& id);
    HttpResponse places(const HttpRequest& request, const QString& id, const protocol::PoiQuery& query);
    HttpResponse route(const HttpRequest& request);
    HttpResponse startNavigation(const HttpRequest& request);
    HttpResponse voiceCommand(const HttpRequest& request);
    // what：locations、snapshot、events 或 actions。
    HttpResponse navigation(const HttpRequest& request, const std::string& session, const std::string& what);
    // 失败抛出 ApiProblem。
    std::shared_ptr<PlannedRoute> plan(const protocol::RouteQuery& query, const std::shared_ptr<std::atomic_bool>& cancelled);

    MapServerOptions options;
    QByteArray tokenDigest;
    RateLimiter limiter, tileLimiter;
    DatasetCatalog catalog;
    OnlineMaps maps;
    NavigationSessions sessions;
    std::atomic<quint64> tilesServed{0};
    std::shared_ptr<std::atomic_int> downloads = std::make_shared<std::atomic_int>(0);
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    std::unique_ptr<HttpServer> http;
};

namespace {
const std::string kPrefix = protocol::kApiPrefix;
const std::string kTiles = kPrefix + "/tiles/", kRoutes = kPrefix + "/routes", kSessions = kPrefix + "/navigation/sessions";
// 导航单独两组：上传定位和动作很快，不能排在搜索后面；快照和事件会等待，不能占住别人的线程。
constexpr int kAnyOtherRevision = 1 << 30;  // 与任何路线版本都不同：快照总是附上路线
enum Lane : std::size_t { QuickLane, TileLane, RouteLane, NavigationLane, WaitingLane };

bool startsWith(const std::string& text, const std::string& prefix) { return text.compare(0, prefix.size(), prefix) == 0; }
bool isVectorTile(const std::string& path) { return path.size() > 4 && path.compare(path.size() - 4, 4, ".mvt") == 0; }

// 路径片段：不解码，含 % 的编号自然找不到。
std::vector<std::string> segments(const std::string& path) {
    std::vector<std::string> parts;
    for (std::size_t from = 0;;) {
        const auto slash = path.find('/', from);
        parts.push_back(path.substr(from, slash == std::string::npos ? slash : slash - from));
        if (slash == std::string::npos) return parts;
        from = slash + 1;
    }
}

qint64 residentMiB() {
    QFile file(QStringLiteral("/proc/self/statm"));
    if (!file.open(QIODevice::ReadOnly)) return 0;
    return file.readAll().split(' ').value(1).toLongLong() * sysconf(_SC_PAGESIZE) / (1024 * 1024);
}

HttpResponse json(const QByteArray& body) {
    HttpResponse r;
    r.body = body.toStdString();
    r.headers.emplace_back("Cache-Control", "no-store");
    return r;
}

// 其他网站的网页表单不能提交 application/json，据此拒绝它们借用户的浏览器访问本机服务。
bool isJson(const HttpRequest& request) {
    const auto type = request.header("content-type");
    return type.substr(0, type.find(';')) == "application/json";
}
}

std::optional<HttpResponse> MapServer::Impl::admit(const HttpRequest& request) {
    if (!(startsWith(request.path, kTiles) ? tileLimiter : limiter).allow(request.remoteAddress))
        return error(ErrorCode::RateLimited, QStringLiteral("请求过于频繁，请稍后再试"), request.requestId);
    if (tokenDigest.isEmpty() && !localHostHeader(request.header("host")))
        return error(ErrorCode::InvalidRequest, QStringLiteral("未设置令牌的服务只接受本机地址"), request.requestId);
    if (request.path == kPrefix + "/health") return std::nullopt;
    if (!authorized(request))
        return error(ErrorCode::Unauthorized, QStringLiteral("访问令牌缺失或不正确"), request.requestId);
    return std::nullopt;
}

HttpResponse MapServer::Impl::handle(const HttpRequest& request) {
    std::string route, method = "GET";
    std::function<HttpResponse()> run;
    const auto parts = startsWith(request.path, kPrefix + "/") ? segments(request.path.substr(kPrefix.size() + 1)) : std::vector<std::string>{};
    const auto is = [&](std::size_t count, const char* first) { return parts.size() == count && parts[0] == first; };
    if (is(1, "health")) {
        route = "/health";
        run = [&] { return health(request); };
    } else if (is(1, "datasets")) {
        route = "/datasets";
        run = [&] { return datasets(request); };
    } else if (is(3, "datasets") && parts[2] == "file") {
        route = "/datasets/{id}/file";
        run = [&] { return datasetFile(request, parts[1]); };
    } else if (is(4, "datasets") && parts[2] == "deltas") {
        route = "/datasets/{id}/deltas/{sha256}";
        run = [&] { return datasetDelta(request, parts[1], parts[3]); };
    } else if (is(3, "datasets") && parts[2] == "pois") {
        route = "/datasets/{id}/pois";
        run = [&] { return placesByAddress(request, QString::fromStdString(parts[1])); };
    } else if (is(4, "datasets") && parts[2] == "pois" && parts[3] == "search") {
        route = "/datasets/{id}/pois/search";
        method = "POST";
        run = [&] { return placesByBody(request, QString::fromStdString(parts[1])); };
    } else if (is(4, "datasets") && parts[2] == "pois" && parts[3] == "names") {
        route = "/datasets/{id}/pois/names";
        method = "POST";
        run = [&] { return placeNames(request, QString::fromStdString(parts[1])); };
    } else if (is(5, "tiles")) {
        route = "/tiles/{dataset}/{z}/{x}/{y}" + std::string(isVectorTile(request.path) ? ".mvt" : ".png");
        run = [&] { return tile(request); };
    } else if (is(1, "routes")) {
        route = "/routes";
        method = "POST";
        run = [&] { return this->route(request); };
    } else if (is(2, "voice") && parts[1] == "commands") {
        route = "/voice/commands";
        method = "POST";
        run = [&] { return voiceCommand(request); };
    } else if (is(2, "navigation") && parts[1] == "sessions") {
        route = "/navigation/sessions";
        method = "POST";
        run = [&] { return startNavigation(request); };
    } else if (is(4, "navigation") && parts[1] == "sessions" &&
               (parts[3] == "locations" || parts[3] == "snapshot" || parts[3] == "events" || parts[3] == "actions")) {
        route = "/navigation/sessions/{id}/" + parts[3];
        method = parts[3] == "locations" || parts[3] == "actions" ? "POST" : "GET";
        run = [&] { return navigation(request, parts[2], parts[3]); };
    }
    HttpResponse response;
    if (!run) response = error(ErrorCode::NotFound, QStringLiteral("接口不存在"), request.requestId);
    else if (method == "POST" ? request.method != "POST" : request.method != "GET" && request.method != "HEAD") {
        response = error(ErrorCode::MethodNotAllowed, QStringLiteral("该接口不支持这种请求方法"), request.requestId);
        response.headers.emplace_back("Allow", method == "POST" ? "POST" : "GET, HEAD");
    } else if (method == "POST" && !isJson(request)) {
        response = error(ErrorCode::InvalidRequest, QStringLiteral("请求的 Content-Type 必须是 application/json"), request.requestId);
    } else {
        try { response = run(); }
        catch (const ApiProblem& e) { response = error(e.code, e.message(), request.requestId); }
    }
    if (!route.empty()) response.route = route;
    return response;
}

HttpResponse MapServer::Impl::tile(const HttpRequest& request) {
    const auto parts = segments(request.path.substr(kTiles.size()));
    const auto invalid = [&](const QString& why) { return error(ErrorCode::InvalidTile, why, request.requestId); };
    const auto number = [](const std::string& text) -> int {
        if (text.empty() || text.size() > 7 || !std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isdigit(c); })) return -1;
        return std::stoi(text);
    };
    std::string last = parts[3];
    const bool vector = isVectorTile(last);
    if (!vector && (last.size() < 5 || last.substr(last.size() - 4) != ".png")) return error(ErrorCode::NotFound, QStringLiteral("接口不存在"), request.requestId);
    last.resize(last.size() - 4);
    ui::TileId id{number(parts[1]), number(parts[2]), number(last), false, true};
    if (id.z < ui::kMinTileZoom || id.z > (vector ? ui::kMaxVectorZoom : ui::kMaxTileZoom) || id.x < 0 || id.y < 0 || id.x >= (1 << id.z) || id.y >= (1 << id.z))
        return invalid(QStringLiteral("瓦片层级或行列号不合法"));
    const QUrlQuery query(QString::fromStdString(request.query));
    const auto value = [&](const char* key, const char* fallback) {
        const auto name = QLatin1String(key);
        return query.hasQueryItem(name) ? query.queryItemValue(name) : QString(QLatin1String(fallback));
    };
    const QString theme = value("theme", "light"), names = value("names", "true"), revision = value("v", "");
    const int size = value("size", "256").toInt();
    if (theme != QLatin1String("light") && theme != QLatin1String("dark")) return invalid(QStringLiteral("theme 只能是 light 或 dark"));
    if (names != QLatin1String("true") && names != QLatin1String("false")) return invalid(QStringLiteral("names 只能是 true 或 false"));
    if (std::find(OnlineMap::kTileSizes.begin(), OnlineMap::kTileSizes.end(), size) == OnlineMap::kTileSizes.end())
        return invalid(QStringLiteral("size 只能是 256、384 或 512"));
    id.dark = theme == QLatin1String("dark");
    id.names = names == QLatin1String("true");

    const auto map = maps.find(QString::fromStdString(parts[0]));
    if (!map) return error(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"), request.requestId);
    if (!revision.isEmpty() && revision != (vector ? OnlineMap::vectorRevisionOf(map->info()) : map->revision())) return error(ErrorCode::DatasetChanged, QStringLiteral("地图已更新，请重新获取列表"), request.requestId);
    if (map->state() == OnlineMap::State::Failed) return error(ErrorCode::Internal, QStringLiteral("这张地图的底图暂时不可用"), request.requestId);
    if (map->state() != OnlineMap::State::Ready) return error(ErrorCode::MapPreparing, QStringLiteral("服务器正在准备这张地图，请稍候"), request.requestId);
    if (vector && id.z == ui::kBuildingTileZoom && map->buildings() != OnlineMap::State::Ready)
        return map->buildings() == OnlineMap::State::Failed ? error(ErrorCode::Internal, QStringLiteral("这张地图的 3D 建筑暂时不可用"), request.requestId)
                                                            : error(ErrorCode::MapPreparing, QStringLiteral("服务器正在准备这张地图的 3D 建筑，请稍候"), request.requestId);

    HttpResponse r;
    r.contentType = vector ? "application/vnd.mapbox-vector-tile" : "image/png";
    r.headers.emplace_back("Cache-Control", revision.isEmpty() ? "private, max-age=300" : "private, max-age=31536000, immutable");
    auto& tiles = map->tiles(size);
    if (!tiles.covers(id)) {
        auto missing = error(ErrorCode::TileNotFound, QStringLiteral("该位置没有地图内容"), request.requestId);
        missing.headers = r.headers;
        return missing;
    }
    const QString content = vector ? OnlineMap::vectorRevisionOf(map->info()) : map->revision() + QStringLiteral("-%1-%2-%3").arg(theme, names).arg(size);
    const std::string etag = "\"" + (content + QStringLiteral("-%1-%2-%3").arg(id.z).arg(id.x).arg(id.y)).toStdString() + "\"";
    r.headers.emplace_back("ETag", etag);
    if (etagMatches(request.header("if-none-match"), etag)) {
        r.status = 304;
        return r;
    }
    if (vector) {
        r.body = map->vectorTile(id.z, id.x, id.y, request.cancelled).toStdString();
        return r;
    }
    r.body = tiles.png(id, request.cancelled).toStdString();
    // 偶尔检查缓存总量；扫描目录较慢，不必每张都做。
    if (++tilesServed % 2000 == 0) tiles.trim();
    return r;
}

HttpResponse MapServer::Impl::placesByAddress(const HttpRequest& request, const QString& id) {
    const QUrlQuery query(QString::fromStdString(request.query));
    protocol::PoiQuery q;
    q.text = query.queryItemValue(QStringLiteral("query"), QUrl::FullyDecoded);
    q.category = query.queryItemValue(QStringLiteral("category"), QUrl::FullyDecoded);
    if (query.hasQueryItem(QStringLiteral("limit"))) q.limit = query.queryItemValue(QStringLiteral("limit")).toInt();
    return places(request, id, q);
}

HttpResponse MapServer::Impl::placesByBody(const HttpRequest& request, const QString& id) {
    protocol::PoiQuery q;
    QString problem;
    if (!protocol::parsePoiQuery(QByteArray::fromStdString(request.body), &q, &problem)) return error(ErrorCode::InvalidRequest, problem, request.requestId);
    return places(request, id, q);
}

HttpResponse MapServer::Impl::placeNames(const HttpRequest& request, const QString& id) {
    QPointF origin;
    int limit = 0;
    QString problem;
    if (!protocol::parsePlaceNamesQuery(QByteArray::fromStdString(request.body), &origin, &limit, &problem)) return error(ErrorCode::InvalidRequest, problem, request.requestId);
    const auto map = maps.find(id);
    if (!map) return error(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"), request.requestId);
    return json(protocol::placeNamesBody(app::PlaceNames::of(map->dataset().cachePath, request.cancelled)->nearest(origin, limit)));
}

HttpResponse MapServer::Impl::places(const HttpRequest& request, const QString& id, const protocol::PoiQuery& q) {
    const auto invalid = [&](const QString& why) { return error(ErrorCode::InvalidRequest, why, request.requestId); };
    const QString text = q.text.trimmed(), category = q.category.trimmed();
    if (text.isEmpty() == category.isEmpty()) return invalid(QStringLiteral("query 和 category 必须且只能填写一个"));
    if (text.size() > 100 || category.size() > 100) return invalid(QStringLiteral("搜索文字不能超过 100 个字符"));
    if (q.limit < 1 || q.limit > 50) return invalid(QStringLiteral("limit 必须在 1 到 50 之间"));
    const auto map = maps.find(id);
    if (!map) return error(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"), request.requestId);
    const auto& info = map->info();
    const QPointF origin = q.origin.value_or(QPointF(info.centerLon, info.centerLat));

    QVector<data::PoiHit> hits;
    if (!text.isEmpty()) {
        hits = data::searchNearestPois(map->dataset().cachePath, text, origin.y(), origin.x(), q.limit + 1, nullptr, request.cancelled);
    } else {
        // “停车场”这样的说法，或“amenity:parking”这样的标签。
        std::optional<app::PlaceCategory> wanted;
        if (const int colon = int(category.indexOf(QLatin1Char(':'))); colon > 0 && colon < category.size() - 1)
            wanted = app::PlaceCategory{category, {{category.left(colon), category.mid(colon + 1)}}};
        else if (bool exact = false; auto spoken = app::placeCategoryFor(category, &exact)) { if (exact) wanted = spoken; }
        if (!wanted) return invalid(QStringLiteral("不认识的类别，可以改用 query 按名称搜索"));
        hits = app::nearestPlaces(map->dataset().cachePath, *wanted, origin, q.limit + 1, 100, request.cancelled);
    }
    if (*request.cancelled) throw std::runtime_error("cancelled");
    const bool truncated = hits.size() > q.limit;
    QVector<protocol::Poi> pois;
    for (int i = 0; i < std::min<int>(q.limit, int(hits.size())); ++i) {
        const auto& p = hits[i].poi;
        pois.append({QStringLiteral("%1:%2").arg(p.osmType).arg(p.osmId), p.name, p.category, p.kind, app::placeKindLabel(p.category, p.kind),
                     QPointF(p.longitude, p.latitude), q.origin ? std::optional(hits[i].distanceM) : std::nullopt});
    }
    return json(protocol::poisBody(pois, truncated));
}

namespace {
// 这张地图能规划的路线模式。
QStringList routeModes(const contracts::OfflinePackageInfo& map) {
    QStringList modes;
    for (const auto mode : app::kRouteModes)
        if (mode != app::RouteMode::FewerSignals || map.features.contains(QLatin1String("trafficSignals"))) modes.append(app::routeModeKey(mode));
    return modes;
}
}  // namespace

std::shared_ptr<PlannedRoute> MapServer::Impl::plan(const protocol::RouteQuery& query, const std::shared_ptr<std::atomic_bool>& cancelled) {
    const auto map = maps.find(query.datasetId);
    if (!map) throw ApiProblem(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"));
    if (residentMiB() >= options.maxMemoryMiB) throw ApiProblem(ErrorCode::ServerBusy, QStringLiteral("服务器内存不足，请稍后再试"));

    app::RoutePlanRequest request;
    request.start = query.origin;
    request.end = query.destination;
    request.mode = app::routeModeFromKey(query.mode);
    if (!routeModes(map->info()).contains(query.mode)) throw ApiProblem(ErrorCode::InvalidRequest, QStringLiteral("这张地图没有红绿灯数据，不能规划少红绿灯的路线"));
    request.known = sessions.routes().roadsBetween(map->info().id, map->revision(), query.origin, query.destination);
    // 没有可用的预处理结果；三种算法的结果相同，直接用 A*。
    request.algorithm = app::RouteAlgorithm::AStar;
    auto planned = std::make_shared<PlannedRoute>();
    try {
        planned->result = app::planRoute(map->dataset(), nullptr, request, cancelled);
    } catch (const app::RoutePlanError& e) {
        using app::RoutePlanFailure;
        const ErrorCode code = e.failure == RoutePlanFailure::NoRoadNearby ? ErrorCode::NoRoadNearby
                             : e.failure == RoutePlanFailure::PointsTooClose ? ErrorCode::PointsTooClose
                             : e.failure == RoutePlanFailure::AreaTooLarge ? ErrorCode::AreaTooLarge
                             : e.failure == RoutePlanFailure::NoRoute ? ErrorCode::NoRoute : ErrorCode::InvalidRequest;
        throw ApiProblem(code, QString::fromUtf8(e.what()));
    }
    planned->datasetId = map->info().id;
    planned->datasetVersionCode = map->info().versionCode;
    planned->revision = map->revision();
    planned->description = describeRoute(planned->datasetId, planned->datasetVersionCode, planned->result,
                                         app::guidance::buildRouteGuidance(planned->result.network.get(), planned->result.route, request.mode));
    return planned;
}

HttpResponse MapServer::Impl::route(const HttpRequest& request) {
    protocol::RouteQuery query;
    QString problem;
    if (!protocol::parseRouteQuery(QByteArray::fromStdString(request.body), &query, &problem)) return error(ErrorCode::InvalidRequest, problem, request.requestId);
    const auto planned = plan(query, request.cancelled);
    auto body = planned->description;
    body.routeId = sessions.routes().add(planned, &body.expiresAtMs);
    return json(protocol::routeBody(body));
}

HttpResponse MapServer::Impl::startNavigation(const HttpRequest& request) {
    protocol::NavigationStart start;
    QString problem;
    if (!protocol::parseNavigationStart(QByteArray::fromStdString(request.body), &start, &problem)) return error(ErrorCode::InvalidRequest, problem, request.requestId);
    if (residentMiB() >= options.maxMemoryMiB) throw ApiProblem(ErrorCode::ServerBusy, QStringLiteral("服务器内存不足，请稍后再试"));
    const auto state = sessions.create(start.clientRequestId, [&]() -> std::shared_ptr<const PlannedRoute> {
        if (start.route) return plan(*start.route, request.cancelled);
        if (auto known = sessions.routes().find(start.routeId)) return known;
        throw ApiProblem(ErrorCode::RouteExpired, QStringLiteral("路线已过期，请重新规划"));
    }, start.route.has_value(), request.cancelled);
    auto response = json(protocol::navigationCreatedBody(state));
    response.status = 201;
    return response;
}

HttpResponse MapServer::Impl::voiceCommand(const HttpRequest& request) {
    protocol::VoiceQuery query;
    QString problem;
    if (!protocol::parseVoiceQuery(QByteArray::fromStdString(request.body), &query, &problem)) return error(ErrorCode::InvalidRequest, problem, request.requestId);
    const auto map = maps.find(query.datasetId);
    if (!map) throw ApiProblem(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"));
    app::VoiceSituation s;
    s.driving = query.driving;
    s.position = query.position;
    s.start = query.start;
    s.destination = query.destination;
    s.viewCenter = query.viewCenter;
    if (!query.sessionId.isEmpty()) {
        // 客户端没有给出的位置和目的地，用会话里的。会话不存在或已结束时返回相应错误。
        const auto session = sessions.snapshot(query.sessionId, query.destination ? 0 : kAnyOtherRevision, 0, 0, request.cancelled);
        s.navigating = session.status != QLatin1String("arrived");
        s.paused = session.paused;
        if (!s.position && session.position) s.position = session.position->at;
        if (!s.destination && session.route) s.destination = session.route->polyline.last();
    }
    return json(protocol::voiceReplyBody(app::interpretHeard(QStringList{query.text} + query.alternatives, s, app::placesIn(map->dataset().cachePath, request.cancelled))));
}

HttpResponse MapServer::Impl::navigation(const HttpRequest& request, const std::string& session, const std::string& what) {
    const QString id = QString::fromStdString(session);
    const QByteArray body = QByteArray::fromStdString(request.body);
    QString problem;
    const auto invalid = [&](const QString& why) { return error(ErrorCode::InvalidRequest, why, request.requestId); };
    if (what == "locations") {
        protocol::LocationUpload upload;
        if (!protocol::parseLocationUpload(body, &upload, &problem)) return invalid(problem);
        auto response = json(protocol::locationReceiptBody(sessions.upload(id, upload)));
        response.status = 202;
        return response;
    }
    if (what == "actions") {
        protocol::NavigationAction action;
        if (!protocol::parseNavigationAction(body, &action, &problem)) return invalid(problem);
        return json(protocol::navigationActionResultBody(sessions.act(id, action, request.cancelled)));
    }
    // 其余两个是 GET：整数参数，缺少时为 0。
    const QUrlQuery query(QString::fromStdString(request.query));
    bool ok = true;
    const auto number = [&](const char* key, qint64 limit) -> qint64 {
        const auto name = QLatin1String(key);
        if (!query.hasQueryItem(name)) return 0;
        bool valid = false;
        const qint64 value = query.queryItemValue(name).toLongLong(&valid);
        if (!valid || value < 0 || value > limit) { ok = false; problem = QStringLiteral("参数 %1 必须是 0 到 %2 的整数").arg(name).arg(limit); }
        return value;
    };
    constexpr qint64 any = 9007199254740991;
    if (what == "snapshot") {
        const auto revision = number("knownRouteRevision", 1000000000), sequence = number("positionSequence", any), wait = number("waitMs", protocol::kMaxSnapshotWaitMs);
        if (!ok) return invalid(problem);
        return json(protocol::navigationStateBody(sessions.snapshot(id, int(revision), sequence, int(wait), request.cancelled)));
    }
    const auto after = number("after", any), wait = number("waitMs", protocol::kMaxEventWaitMs);
    if (!ok) return invalid(problem);
    return json(protocol::navigationNoticesBody(sessions.events(id, after, int(wait), request.cancelled)));
}

HttpResponse MapServer::Impl::health(const HttpRequest& request) {
    QJsonObject o{{"service", QLatin1String(protocol::kServiceName)},
                  {"apiVersion", QLatin1String(protocol::kApiVersion)},
                  {"status", residentMiB() >= options.maxMemoryMiB ? "degraded" : "ok"},
                  {"serverTimeMs", double(QDateTime::currentMSecsSinceEpoch())}};
    if (authorized(request)) {
        o["version"] = QStringLiteral(P1_SERVER_VERSION);
        o["uptimeMs"] = double(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count());
        o["datasets"] = int(catalog.datasets()->size());
        o["sessions"] = QJsonObject{{"active", sessions.active()}, {"max", options.sessions.maxSessions}};
        o["limits"] = QJsonObject{{"maxBodyBytes", double(options.http.maxBodyBytes)}, {"maxDownloads", options.maxDownloads},
                                  {"maxSamplesPerRequest", protocol::kMaxLocationSamples}, {"maxEventWaitMs", protocol::kMaxEventWaitMs},
                                  {"maxTextLength", protocol::kMaxVoiceTextLength}};
    }
    HttpResponse r;
    r.body = QJsonDocument(o).toJson(QJsonDocument::Compact).toStdString();
    r.headers.emplace_back("Cache-Control", "no-store");
    return r;
}

HttpResponse MapServer::Impl::datasets(const HttpRequest& request) {
    maps.refresh();  // 有新地图时开始准备底图
    QVector<protocol::DatasetOffer> list;
    const auto snapshot = catalog.datasets();
    const QVector<int> sizes(OnlineMap::kTileSizes.begin(), OnlineMap::kTileSizes.end());
    for (const auto& entry : *snapshot)
        list.append({entry.info, protocol::TileInfo{ui::kMinTileZoom, ui::kMaxTileZoom, sizes, {QStringLiteral("light"), QStringLiteral("dark")}, OnlineMap::revisionOf(entry.info)},
                     protocol::VectorTileInfo{0, ui::kMaxVectorZoom, OnlineMap::vectorRevisionOf(entry.info), QString::fromUtf8(ui::kBuildingAttribution)}, routeModes(entry.info)});
    const QByteArray body = protocol::datasetsBody(list);
    const std::string etag = "\"" + digest(body).toHex().left(32).toStdString() + "\"";
    HttpResponse r;
    r.headers.emplace_back("Cache-Control", "no-cache");
    r.headers.emplace_back("ETag", etag);
    if (etagMatches(request.header("if-none-match"), etag)) {
        r.status = 304;
        return r;
    }
    r.body = body.toStdString();
    return r;
}

HttpResponse MapServer::Impl::datasetFile(const HttpRequest& request, const std::string& id) {
    auto entry = catalog.find(QString::fromStdString(id));
    if (!entry) return error(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"), request.requestId);
    const int fd = catalog.open(&*entry);
    if (fd < 0 && catalog.find(entry->info.id)) return error(ErrorCode::MapPreparing, QStringLiteral("服务器正在核对刚更新的地图，请稍后再试"), request.requestId);
    if (fd < 0) return error(ErrorCode::DatasetNotFound, QStringLiteral("没有这个地图"), request.requestId);
    return sendFile(request, fd, *entry, "application/vnd.sqlite3");
}

HttpResponse MapServer::Impl::datasetDelta(const HttpRequest& request, const std::string& id, const std::string& base) {
    DatasetCatalog::File delta;
    const int fd = catalog.openDelta(QString::fromStdString(id), QString::fromStdString(base), &delta);
    if (fd < 0) return error(ErrorCode::NotFound, QStringLiteral("没有适用于这个旧版本的更新包，请下载整份地图"), request.requestId);
    return sendFile(request, fd, delta, "application/zstd");
}

// 发送整个文件或其中一段；fd 由本函数负责关闭。
HttpResponse MapServer::Impl::sendFile(const HttpRequest& request, int fd, const DatasetCatalog::File& source, const char* contentType) {
    auto file = std::make_shared<FileSlice>(fd, 0, 0, nullptr);  // 提前返回时由它关闭文件

    const auto size = std::uint64_t(source.bytes);
    const std::string etag = "\"" + source.sha256.toStdString() + "\"";
    HttpResponse r;
    r.contentType = contentType;
    r.headers.emplace_back("Accept-Ranges", "bytes");
    r.headers.emplace_back("ETag", etag);
    r.headers.emplace_back("Cache-Control", "no-cache");
    if (etagMatches(request.header("if-none-match"), etag)) {
        r.status = 304;
        return r;
    }
    std::uint64_t offset = 0, length = size;
    const auto rangeHeader = request.header("range");
    const auto ifRange = request.header("if-range");
    if (!rangeHeader.empty() && (ifRange.empty() || ifRange == etag)) {
        ByteRange range{};
        switch (parseRange(rangeHeader, size, &range)) {
        case RangeResult::Whole: break;
        case RangeResult::Unsatisfiable: {
            auto refused = error(ErrorCode::RangeNotSatisfiable, QStringLiteral("续传位置超出文件长度"), request.requestId);
            refused.headers.emplace_back("Content-Range", "bytes */" + std::to_string(size));
            return refused;
        }
        case RangeResult::Partial:
            offset = range.first;
            length = range.last - range.first + 1;
            r.status = 206;
            r.headers.emplace_back("Content-Range", "bytes " + std::to_string(range.first) + "-" + std::to_string(range.last) + "/" + std::to_string(size));
        }
    }
    if (request.method == "HEAD") {
        r.contentLength = length;
        return r;
    }
    if (downloads->fetch_add(1) >= options.maxDownloads) {
        --*downloads;
        return error(ErrorCode::ServerBusy, QStringLiteral("同时下载的人数已满，请稍后再试"), request.requestId);
    }
    std::shared_ptr<void> lease(nullptr, [counter = downloads](void*) { --*counter; });
    r.file = std::make_shared<FileSlice>(::dup(fd), offset, length, std::move(lease));
    return r;
}

MapServer::MapServer(MapServerOptions options) : impl_(std::make_unique<Impl>(std::move(options))) {}
MapServer::~MapServer() { stop(); }

std::optional<QString> MapServer::start() {
    if (auto problem = configurationProblem(impl_->options)) return problem;
    auto& http = impl_->options.http;
    http.lanes = {HttpLane{2, 32, impl_->options.quickTimeoutMs}, HttpLane{impl_->options.tileThreads, 256, impl_->options.tileTimeoutMs},
                  HttpLane{impl_->options.routeThreads, 32, impl_->options.routeTimeoutMs},
                  HttpLane{2, 64, impl_->options.quickTimeoutMs},
                  HttpLane{impl_->options.sessions.maxSessions * 2 + 4, 128, protocol::kMaxEventWaitMs + 5000}};
    impl_->catalog.datasets();  // 核对数据文件要读完整个文件，放在开始监听之前，不让第一个请求等待
    impl_->maps.refresh();
    impl_->maps.pruneCache();
    HttpCallbacks callbacks;
    auto* impl = impl_.get();
    callbacks.lane = [](const HttpRequest& r) -> std::size_t {
        if (startsWith(r.path, kSessions + "/")) return r.method == "GET" ? WaitingLane : NavigationLane;
        return startsWith(r.path, kTiles) ? TileLane : r.path == kRoutes || r.path == kSessions ? RouteLane : QuickLane;
    };
    callbacks.admit = [impl](const HttpRequest& r) { return impl->admit(r); };
    callbacks.handle = [impl](const HttpRequest& r) { return impl->handle(r); };
    callbacks.problem = [](HttpProblem kind, const std::string& id) {
        switch (kind) {
        case HttpProblem::LengthRequired: return error(ErrorCode::LengthRequired, QStringLiteral("请求必须带 Content-Length，不接受分块传输"), id);
        case HttpProblem::BodyTooLarge: return error(ErrorCode::BodyTooLarge, QStringLiteral("请求内容过大"), id);
        case HttpProblem::HeadersTooLarge: return error(ErrorCode::HeadersTooLarge, QStringLiteral("请求头过大"), id);
        case HttpProblem::Busy: return error(ErrorCode::ServerBusy, QStringLiteral("服务器繁忙，请稍后再试"), id);
        case HttpProblem::Timeout: return error(ErrorCode::Timeout, QStringLiteral("服务器计算超时，请稍后再试"), id);
        case HttpProblem::Internal: return error(ErrorCode::Internal, QStringLiteral("服务器内部错误"), id);
        case HttpProblem::BadRequest: break;
        }
        return error(ErrorCode::InvalidRequest, QStringLiteral("请求格式不正确"), id);
    };
    callbacks.log = [impl](const HttpLogEntry& e) {
        char text[200];
        std::snprintf(text, sizeof text, " %d %llu字节 %.1fms%s", e.status, static_cast<unsigned long long>(e.bytes), e.milliseconds,
                      e.completed ? "" : " 客户端提前断开");
        impl->write(e.requestId + " " + e.method + " " + e.route + text);
    };
    impl_->http = std::make_unique<HttpServer>(impl_->options.http, std::move(callbacks));
    if (auto problem = impl_->http->start()) return QString::fromStdString(*problem);
    return std::nullopt;
}

void MapServer::stop() {
    if (impl_->http) impl_->http->stop();
    impl_->sessions.stop();
    impl_->maps.stop();
}
bool MapServer::mapsReady() {
    const auto snapshot = impl_->catalog.datasets();
    for (const auto& entry : *snapshot) {
        const auto map = impl_->maps.find(entry.info.id);
        if (map && (map->state() == OnlineMap::State::Preparing || map->buildings() == OnlineMap::State::Preparing)) return false;
    }
    return true;
}
std::uint16_t MapServer::port() const { return impl_->http ? impl_->http->port() : 0; }

}  // namespace p1::server
