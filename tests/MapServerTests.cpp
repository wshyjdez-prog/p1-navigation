// 地图服务端与下载客户端：真实 HttpServer（本机端口）+ 真实 LinuxStorageAdapter + 真实导入的小地图。
// 只有“无响应、错误内容、跳转”这类正常服务端不会产生的情况使用桩服务器。
#include "contracts/ImportedDataset.h"
#include "data/import/DatasetRelease.h"
#include "data/import/OsmImportParser.h"
#include "data/import/Sqlite.h"
#include "pal/linux/storage/LinuxStorageAdapter.h"
#include "pal/linux/storage/StorageIo.h"
#include "protocol/Protocol.h"
#include "remote/HttpPackageSource.h"
#include "server/DatasetCatalog.h"
#include "server/DatasetPublisher.h"
#include "server/MapServer.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>

#include <mutex>

using namespace p1;
using contracts::StorageErrorCode;

namespace {

constexpr char kToken[] = "test-token-0123456789-abcdefghijklmnop";

QByteArray sampleOsm() {
    return R"(<osm version="0.6">
<bounds minlat="10" minlon="80" maxlat="60" maxlon="140"/>
<node id="1" lat="30.593" lon="114.305"/><node id="2" lat="30.593" lon="114.307"/><node id="3" lat="30.594" lon="114.307"/>
<node id="9" lat="30.5931" lon="114.306"><tag k="amenity" v="parking"/><tag k="name" v="测试停车场"/></node>
<way id="10"><nd ref="1"/><nd ref="2"/><nd ref="3"/><tag k="highway" v="residential"/><tag k="name" v="测试路"/></way></osm>)";
}

QByteArray fileSha(const QString& path) {
    QFile f(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!f.open(QIODevice::ReadOnly) || !hash.addData(&f)) return {};
    return hash.result().toHex();
}

struct Reply {
    int status = 0;
    QByteArray head, body;
    QByteArray header(const QByteArray& name) const {
        for (const auto& line : head.split('\n')) {
            const int colon = line.indexOf(':');
            if (colon > 0 && line.left(colon).trimmed().toLower() == name.toLower()) return line.mid(colon + 1).trimmed();
        }
        return {};
    }
    QString code() const { return QJsonDocument::fromJson(body).object()["error"].toObject()["code"].toString(); }
};

Reply parseReply(const QByteArray& raw) {
    Reply r;
    const int split = raw.indexOf("\r\n\r\n");
    r.head = raw.left(split);
    r.body = split < 0 ? QByteArray() : raw.mid(split + 4);
    r.status = r.head.split(' ').value(1).toInt();
    return r;
}

// 直接写 TCP，能发出正常客户端不会发的请求。服务端在自己的线程里，阻塞等待没有问题。
Reply raw(quint16 port, const QByteArray& request, int waitMs = 5000) {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port);
    if (!socket.waitForConnected(2000)) return {};
    socket.write(request);
    QByteArray all;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < waitMs) {
        if (socket.waitForReadyRead(100)) all += socket.readAll();
        else if (socket.state() != QAbstractSocket::ConnectedState) break;
    }
    return parseReply(all + socket.readAll());
}

Reply get(quint16 port, const QByteArray& path, const QByteArray& extra = {}, const QByteArray& method = "GET") {
    return raw(port, method + " /api/v1" + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n" + extra + "\r\n");
}
QByteArray bearer(const QByteArray& token = kToken) { return "Authorization: Bearer " + token + "\r\n"; }

// 下载来源只能在工作线程调用；同时让主线程的桩服务器继续工作。
template <typename F> auto offThread(F f) {
    auto future = QtConcurrent::run(std::move(f));
    while (!future.isFinished()) QTest::qWait(5);
    return future.result();
}

// 返回固定内容的桩服务器，运行在主线程。
class StubServer : public QTcpServer {
public:
    std::function<QByteArray(const QByteArray& request)> respond;
    QList<QByteArray> requests;
    StubServer() {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                auto buffer = std::make_shared<QByteArray>();
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
                    *buffer += socket->readAll();
                    if (!buffer->contains("\r\n\r\n")) return;
                    requests.append(*buffer);
                    const QByteArray answer = respond ? respond(*buffer) : QByteArray();
                    buffer->clear();
                    if (answer.isEmpty()) return;  // 不响应
                    socket->write(answer);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
    QString address() const { return QStringLiteral("http://127.0.0.1:%1").arg(serverPort()); }
    static QByteArray ok(const QByteArray& body, const QByteArray& extra = {}) {
        return "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n" + extra + "\r\n" + body;
    }
    static QByteArray health() { return ok(R"({"service":"p1-map-server","apiVersion":"1","status":"ok"})"); }
};

}  // namespace

class MapServerTests : public QObject {
    Q_OBJECT
private:
    std::unique_ptr<QTemporaryDir> dir_;
    QString small_, large_;  // 导入得到的数据文件；large_ 约 24 MB，超过套接字缓冲，能观察到下载中途
    std::unique_ptr<server::MapServer> server_;
    std::mutex logMutex_;
    QByteArray log_;

    QString dataDir() const { return dir_->filePath("data"); }
    bool publish(const QString& id, const QString& version, const QString& source, bool replace = false, QString* error = nullptr) {
        QString why;
        const bool ok = server::publishDataset({source, dataDir(), id, QStringLiteral("测试地图"), version, replace}, nullptr, &why);
        if (error) *error = why;
        else if (!ok) qWarning() << why;
        return ok;
    }
    bool start(std::function<void(server::MapServerOptions&)> change = {}) {
        server::MapServerOptions options;
        options.http.port = 0;
        options.dataDirectory = dataDir();
        options.requestsPerSecond = 0;
        options.log = [this](const std::string& line) {
            std::lock_guard<std::mutex> lock(logMutex_);
            log_ += QByteArray::fromStdString(line) + '\n';
        };
        if (change) change(options);
        server_ = std::make_unique<server::MapServer>(std::move(options));
        const auto problem = server_->start();
        if (problem) qWarning() << *problem;
        return !problem;
    }
    quint16 port() const { return server_->port(); }
    QString address() const { return QStringLiteral("http://127.0.0.1:%1").arg(port()); }
    QByteArray logText() { std::lock_guard<std::mutex> lock(logMutex_); return log_; }

    std::unique_ptr<storage::LinuxStorageAdapter> openStorage() {
        auto adapter = std::make_unique<storage::LinuxStorageAdapter>(contracts::StoragePaths::resolve(dir_->filePath("client")));
        contracts::StorageError error;
        if (!adapter->open(&error)) { qWarning() << error.toString(); return nullptr; }
        return adapter;
    }
    static QString installedFile(storage::LinuxStorageAdapter& adapter, const QString& id) {
        return adapter.offline().resourcePath(id, QLatin1String(protocol::kDatasetFilePath));
    }
    std::shared_ptr<remote::HttpPackageSource> source(const QString& address, const QByteArray& token = {}) {
        contracts::StorageError error;
        auto s = remote::HttpPackageSource::fromAddress(address, token, &error, {800, 800});
        if (!s) qWarning() << error.toString();
        return s;
    }

private slots:
    void init() {
        dir_ = std::make_unique<QTemporaryDir>();
        QVERIFY(dir_->isValid());
        qputenv("XDG_CACHE_HOME", dir_->filePath("cache").toUtf8());  // 下载缓存也隔离
        QVERIFY(QDir().mkpath(dir_->filePath("private-source")));
        QFile osm(dir_->filePath("private-source/city.osm"));
        QVERIFY(osm.open(QIODevice::WriteOnly) && osm.write(sampleOsm()) > 0);
        osm.close();
        const auto imported = data::OsmImportParser(dir_->filePath("imports")).parse(osm.fileName(), {}, {}, {});
        QVERIFY2(imported.ok, qPrintable(imported.error));
        small_ = imported.cachePath;
        large_ = dir_->filePath("large.sqlite");
        QVERIFY(QFile::copy(small_, large_));
        data::detail::Db(large_).exec("CREATE TABLE padding(x BLOB); INSERT INTO padding VALUES(randomblob(24000000));");
        log_.clear();
    }
    void cleanup() { server_.reset(); dir_.reset(); }

    // ---------------- 发布 ----------------
    void publishedFileHasNoLocalPath() {
        const QByteArray before = fileSha(small_);
        QVERIFY(publish("city", "2026.12.24", small_));
        QCOMPARE(fileSha(small_), before);  // 原文件不改动

        contracts::OfflinePackageInfo info;
        const QString body = dataDir() + "/city/data/map.sqlite";
        QFile f(body);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray bytes = f.readAll();
        QVERIFY(!bytes.contains("private-source"));
        QVERIFY(!bytes.contains(dir_->path().toUtf8()));
        const auto summary = data::ImportedDataset(body).summary();
        QVERIFY(summary.ok && summary.filePath.isEmpty() && summary.stats.roads == 1);

        // 范围按道路统计，不用文件头里夸大的 80–140 度。
        const auto release = data::describeDataset(body);
        QVERIFY(std::abs(release.bounds.minLon - 114.305) < 1e-6 && std::abs(release.bounds.maxLon - 114.307) < 1e-6);
        QCOMPARE(release.formatVersion, data::supportedDatasetFormat());
        QVERIFY(release.features.contains("turnRestrictions") && release.features.contains("buildingHeights"));
        QVERIFY(QDir(dataDir()).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot) == QStringList{"city"});  // 没有残留的临时目录
    }

    void publishRejectsWrongInput() {
        QString error;
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(!publish("city", "2026.12.24", small_, false, &error) && error.contains("--replace"));
        QVERIFY(!publish("city", "2026.12.01", small_, false, &error));
        QVERIFY(publish("city", "2026.12.25", small_));
        QVERIFY(publish("city", "2026.12.01", small_, true));
        QVERIFY(!publish("../city", "2026.12.24", small_, false, &error));
        QVERIFY(!publish("other", "", small_, false, &error));
        QVERIFY(!publish("other", "2026.12.24", dir_->filePath("missing.sqlite"), false, &error));
        const QString text = dir_->filePath("not-a-map.sqlite");
        QFile f(text);
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write("hello") == 5);
        f.close();
        QVERIFY(!publish("other", "2026.12.24", text, false, &error));
        QVERIFY(!QFileInfo::exists(dataDir() + "/other"));
    }

    // ---------------- 服务端 ----------------
    void configurationRules() {
        server::MapServerOptions o;
        QVERIFY(!server::configurationProblem(o));                       // 本机、无令牌
        o.http.address = "0.0.0.0";
        QVERIFY(server::configurationProblem(o));                        // 对外、无令牌
        o.token = "short";
        QVERIFY(server::configurationProblem(o));
        o.token = kToken;
        QVERIFY(!server::configurationProblem(o));
        o.token = QByteArray(40, 'x') + "\n";
        QVERIFY(server::configurationProblem(o));
        o.token = "short";
        o.http.address = "127.0.0.1";
        QVERIFY(server::configurationProblem(o));                        // 本机也不接受过短的令牌
        o.token.clear();
        o.http.address = "example.com";
        QVERIFY(server::configurationProblem(o));
        QVERIFY(start());
        server::MapServerOptions same;
        same.http.port = port();
        same.dataDirectory = dataDir();
        server::MapServer second(same);
        const auto problem = second.start();
        QVERIFY(problem && problem->contains(QStringLiteral("无法监听")));  // 端口被占用
    }

    void tokenProtectsEverythingButHealth() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start([](auto& o) { o.token = kToken; }));
        const auto open = get(port(), "/health");
        QCOMPARE(open.status, 200);
        const auto fields = QJsonDocument::fromJson(open.body).object();
        QCOMPARE(fields["service"].toString(), QStringLiteral("p1-map-server"));
        QVERIFY(!fields.contains("datasets") && !fields.contains("version"));
        QVERIFY(QJsonDocument::fromJson(get(port(), "/health", bearer()).body).object().contains("datasets"));
        for (const QByteArray path : {"/datasets", "/datasets/city/file", "/nothing"}) {
            for (const QByteArray extra : {QByteArray(), bearer("wrong-token-0123456789-abcdefghijklmnop"), QByteArray("Authorization: Basic abc\r\n"),
                                           QByteArray("Authorization: Bearer \r\n"), bearer(QByteArray(kToken) + "x")}) {
                const auto r = get(port(), path, extra);
                QCOMPARE(r.status, 401);
                QCOMPARE(r.code(), QStringLiteral("UNAUTHORIZED"));
            }
        }
        QCOMPARE(get(port(), QByteArray("/datasets?token=") + kToken).status, 401);  // 不接受网址里的令牌
        QCOMPARE(get(port(), "/datasets", bearer()).status, 200);
        QCOMPARE(get(port(), "/datasets", QByteArray("authorization: bearer ") + kToken + "\r\n").status, 200);
        QByteArray log;  // 只看请求记录：后台准备好地图时也会写一行，其中有城市编号
        for (const auto& line : logText().split('\n')) if (!line.contains("数据集")) log += line + '\n';
        QVERIFY(!log.contains(kToken) && !log.contains("wrong-token") && !log.contains("city"));
        QVERIFY(log.contains("/datasets/{id}/file") || log.contains(" 401 "));
    }

    void malformedRequests() {
        QVERIFY(start());
        QCOMPARE(raw(port(), "GARBAGE\r\n\r\n").status, 400);
        QCOMPARE(raw(port(), "GET /api/v1/health HTTP/1.1\r\nHost: evil.example\r\nConnection: close\r\n\r\n").status, 400);
        QCOMPARE(raw(port(), "GET /api/v1/health HTTP/1.1\r\nConnection: close\r\n\r\n").status, 400);  // 没有 Host
        QCOMPARE(raw(port(), "GET /api/v1/health HTTP/1.1\r\nHost: localhost:9\r\nConnection: close\r\n\r\n").status, 200);
        QCOMPARE(raw(port(), "GET /api/v1/health HTTP/1.1\r\nHost: [::1]:9\r\nConnection: close\r\n\r\n").status, 200);
        const auto headers = get(port(), "/health", "X-Long: " + QByteArray(9000, 'a') + "\r\n");
        QCOMPARE(headers.status, 431);
        QCOMPARE(headers.code(), QStringLiteral("HEADERS_TOO_LARGE"));
        QCOMPARE(get(port(), "/datasets", "Content-Length: 70000\r\n", "POST").status, 413);
        const auto chunked = get(port(), "/datasets", "Transfer-Encoding: chunked\r\n", "POST");
        QCOMPARE(chunked.status, 411);
        QCOMPARE(chunked.code(), QStringLiteral("LENGTH_REQUIRED"));
        const auto method = get(port(), "/datasets", "Content-Length: 0\r\n", "DELETE");
        QCOMPARE(method.status, 405);
        QCOMPARE(method.header("Allow"), QByteArray("GET, HEAD"));
        const auto missing = get(port(), "/nothing");
        QCOMPARE(missing.status, 404);
        QCOMPARE(missing.code(), QStringLiteral("NOT_FOUND"));
        QVERIFY(!missing.header("X-Request-Id").isEmpty() && missing.body.contains(missing.header("X-Request-Id")));
    }

    void datasetListAndUnsafeIds() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QFile secret(dir_->filePath("secret.txt"));
        QVERIFY(secret.open(QIODevice::WriteOnly) && secret.write("secret") == 6);
        secret.close();
        QVERIFY(start());
        const auto list = get(port(), "/datasets");
        QCOMPARE(list.status, 200);
        const auto city = QJsonDocument::fromJson(list.body).object()["datasets"].toArray().at(0).toObject();
        QCOMPARE(city["id"].toString(), QStringLiteral("city"));
        QCOMPARE(city["versionCode"].toInt(), 20261224);
        QCOMPARE(city["sha256"].toString().toLatin1(), fileSha(dataDir() + "/city/data/map.sqlite"));
        QCOMPARE(qint64(city["sizeBytes"].toDouble()), QFileInfo(dataDir() + "/city/data/map.sqlite").size());
        QVERIFY(city["bounds"].toObject().contains("minLatitude") && city["center"].toObject().contains("longitude"));
        QVERIFY(!list.body.contains(dir_->path().toUtf8()));
        const auto unchanged = get(port(), "/datasets", "If-None-Match: " + list.header("ETag") + "\r\n");
        QCOMPARE(unchanged.status, 304);
        QVERIFY(unchanged.body.isEmpty());

        for (const QByteArray id : {"..", ".", "%2e%2e", "..%2f..%2fsecret.txt", "city%00", "CITY", "", "city/../city", "../../secret.txt", ".publish-x"}) {
            const auto r = get(port(), "/datasets/" + id + "/file");
            QVERIFY2(r.status == 404 && !r.body.contains("secret\n") && r.code().endsWith("NOT_FOUND"), id.constData());
        }

        // 文件被改动（大小不变）或换成符号链接后不再提供。
        const QString body = dataDir() + "/city/data/map.sqlite";
        QFile f(body);
        QVERIFY(f.open(QIODevice::ReadWrite) && f.seek(f.size() - 1) && f.write("\x7f", 1) == 1);
        f.close();
        QTRY_COMPARE_WITH_TIMEOUT(get(port(), "/datasets/city/file").status, 404, 5000);
        QVERIFY(QFile::remove(body) && QFile::link(secret.fileName(), body));
        QTest::qWait(1100);
        QCOMPARE(get(port(), "/datasets/city/file").status, 404);
        QVERIFY(logText().contains("SHA-256"));
    }

    void fileRanges() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start());
        QFile f(dataDir() + "/city/data/map.sqlite");
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray content = f.readAll();
        const QByteArray size = QByteArray::number(content.size()), path = "/datasets/city/file";
        const auto whole = get(port(), path);
        QCOMPARE(whole.status, 200);
        QCOMPARE(whole.body, content);
        const QByteArray etag = whole.header("ETag");
        QCOMPARE(etag, '"' + fileSha(f.fileName()) + '"');
        const auto head = get(port(), path, {}, "HEAD");
        QVERIFY(head.status == 200 && head.body.isEmpty() && head.header("Content-Length") == size);
        const auto tail = get(port(), path, "Range: bytes=100-\r\nIf-Range: " + etag + "\r\n");
        QCOMPARE(tail.status, 206);
        QCOMPARE(tail.body, content.mid(100));
        QCOMPARE(tail.header("Content-Range"), "bytes 100-" + QByteArray::number(content.size() - 1) + "/" + size);
        QCOMPARE(get(port(), path, "Range: bytes=10-19\r\n").body, content.mid(10, 10));
        QCOMPARE(get(port(), path, "Range: bytes=-7\r\n").body, content.right(7));
        QCOMPARE(get(port(), path, "Range: bytes=5-99999999999\r\n").body, content.mid(5));
        const auto beyond = get(port(), path, "Range: bytes=" + size + "-\r\n");
        QCOMPARE(beyond.status, 416);
        QCOMPARE(beyond.header("Content-Range"), "bytes */" + size);
        // 内容已变、写法不认识、多段：返回整个文件。
        for (const QByteArray extra : {QByteArray("Range: bytes=100-\r\nIf-Range: \"old\"\r\n"), QByteArray("Range: bytes=9-3\r\n"), QByteArray("Range: bytes=a-b\r\n"),
                                       QByteArray("Range: items=1-2\r\n"), QByteArray("Range: bytes=0-1,5-6\r\n"), QByteArray("Range: bytes=99999999999999999999-\r\n")}) {
            const auto r = get(port(), path, extra);
            QVERIFY2(r.status == 200 && r.body.size() == content.size(), extra.constData());
        }
        QCOMPARE(get(port(), path, "If-None-Match: " + etag + "\r\n").status, 304);
    }

    // 第二次发布生成差量：列表、续传、核对与整份文件相同；客户端只下载差量。
    void deltaBetweenVersions() {
        const QString changed = dir_->filePath("changed.sqlite");
        QVERIFY(QFile::copy(large_, changed));
        data::detail::Db(changed).exec("INSERT INTO padding VALUES(randomblob(50000));");
        QVERIFY(publish("city", "2026.12.24", large_));
        QVERIFY(start());
        const auto listed = [&] { return QJsonDocument::fromJson(get(port(), "/datasets").body).object()["datasets"].toArray().at(0).toObject(); };
        QVERIFY(!listed().contains("deltas"));  // 第一次发布没有旧版
        const QByteArray oldSha = fileSha(dataDir() + "/city/data/map.sqlite");
        auto storage = openStorage();
        contracts::StorageError error;
        QVERIFY2(storage->offline().updateFromSource(*source(address()), "city", {}, {}, nullptr, &error), qPrintable(error.toString()));

        QVERIFY(publish("city", "2026.12.25", changed));
        QTest::qWait(1100);
        const auto offered = listed()["deltas"].toArray();
        QCOMPARE(offered.size(), 1);
        const auto delta = offered[0].toObject();
        QCOMPARE(delta["fromSha256"].toString().toLatin1(), oldSha);
        const qint64 size = qint64(delta["sizeBytes"].toDouble());
        QVERIFY2(size > 50000 && size < 200000, QByteArray::number(size).constData());
        const QByteArray path = "/datasets/city/deltas/" + oldSha;
        const auto whole = get(port(), path);
        QCOMPARE(whole.status, 200);
        QCOMPARE(QCryptographicHash::hash(whole.body, QCryptographicHash::Sha256).toHex(), delta["sha256"].toString().toLatin1());
        const auto tail = get(port(), path, "Range: bytes=100-\r\nIf-Range: " + whole.header("ETag") + "\r\n");
        QCOMPARE(tail.status, 206);
        QCOMPARE(tail.body, whole.body.mid(100));
        QCOMPARE(get(port(), path, {}, "HEAD").header("Content-Length"), QByteArray::number(size));
        for (const QByteArray other : {QByteArray(64, '0'), QByteArray(".."), QByteArray("..%2f..%2fmanifest.json"), QByteArray()})
            QCOMPARE(get(port(), "/datasets/city/deltas/" + other).status, 404);

        const QByteArray before = logText();
        contracts::PackageUpdatePlan plan;
        QVERIFY2(storage->offline().updateFromSource(*source(address()), "city", {}, {}, &plan, &error), qPrintable(error.toString()));
        QCOMPARE(plan.transferBytes(), size);
        QCOMPARE(fileSha(installedFile(*storage, "city")), fileSha(dataDir() + "/city/data/map.sqlite"));
        QTRY_VERIFY(logText().mid(before.size()).contains("/datasets/{id}/deltas/{sha256} 200"));
        QVERIFY(!logText().mid(before.size()).contains("/datasets/{id}/file"));

        // 服务端的差量文件损坏：不再提供，地图照常可以下载。
        const QString deltas = dataDir() + "/city/deltas";
        QFile f(deltas + "/" + QDir(deltas).entryList(QDir::Files).value(0));
        QVERIFY(f.open(QIODevice::ReadWrite) && f.seek(size / 2) && f.write("oops") == 4);
        f.close();
        QTRY_VERIFY_WITH_TIMEOUT(!listed().contains("deltas"), 5000);
        QCOMPARE(get(port(), path).status, 404);
        QCOMPARE(get(port(), "/datasets/city/file", {}, "HEAD").status, 200);

        // 服务端的旧文件已被改动：客户端手里不是这份内容，不生成差量，但仍可发布。
        QFile map(dataDir() + "/city/data/map.sqlite");
        QVERIFY(map.open(QIODevice::ReadWrite) && map.seek(map.size() - 9) && map.write("oops") == 4);
        map.close();
        QString why, warning;
        QVERIFY2(server::publishDataset({large_, dataDir(), "city", {}, "2026.12.26"}, nullptr, &why, &warning), qPrintable(why));
        QVERIFY(warning.contains(QStringLiteral("不一致")));
        QVERIFY(!QFileInfo::exists(deltas));
    }

    void downloadSlotsAndConcurrency() {
        QVERIFY(publish("city", "2026.12.24", large_));
        QVERIFY(start([](auto& o) { o.maxDownloads = 4; }));
        const QByteArray expected = fileSha(dataDir() + "/city/data/map.sqlite");
        QList<QFuture<QByteArray>> clients;
        QThreadPool pool;
        pool.setMaxThreadCount(4);
        for (int i = 0; i < 4; ++i)
            clients.append(QtConcurrent::run(&pool, [p = port()] { return QCryptographicHash::hash(get(p, "/datasets/city/file").body, QCryptographicHash::Sha256).toHex(); }));
        for (auto& c : clients) QCOMPARE(c.result(), expected);

        // 四个只请求、不读取的客户端占满名额。
        std::vector<std::unique_ptr<QTcpSocket>> slow;
        for (int i = 0; i < 4; ++i) {
            slow.push_back(std::make_unique<QTcpSocket>());
            slow.back()->setReadBufferSize(1024);
            slow.back()->connectToHost(QHostAddress::LocalHost, port());
            QVERIFY(slow.back()->waitForConnected());
            slow.back()->write("GET /api/v1/datasets/city/file HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
            QVERIFY(slow.back()->waitForReadyRead(3000));
        }
        const auto busy = get(port(), "/datasets/city/file");
        QCOMPARE(busy.status, 503);
        QCOMPARE(busy.code(), QStringLiteral("SERVER_BUSY"));
        QVERIFY(!busy.header("Retry-After").isEmpty());
        QCOMPARE(get(port(), "/datasets").status, 200);  // 下载占满时其他接口照常
        slow.clear();                                      // 断开即归还名额
        QTRY_COMPARE_WITH_TIMEOUT(get(port(), "/datasets/city/file", "Range: bytes=0-9\r\n").status, 206, 5000);
    }

    void connectionLimitIdleTimeoutAndRate() {
        QVERIFY(start([](auto& o) { o.http.maxConnections = 3; o.http.idleTimeoutMs = 400; o.requestsPerSecond = 5; }));
        std::vector<std::unique_ptr<QTcpSocket>> idle;
        for (int i = 0; i < 3; ++i) {
            idle.push_back(std::make_unique<QTcpSocket>());
            idle.back()->connectToHost(QHostAddress::LocalHost, port());
            QVERIFY(idle.back()->waitForConnected());
        }
        QTRY_COMPARE_WITH_TIMEOUT(get(port(), "/health").status, 503, 300);
        for (auto& s : idle) QVERIFY(s->state() == QAbstractSocket::UnconnectedState || s->waitForDisconnected(3000));  // 闲置后被关闭
        QTRY_COMPARE_WITH_TIMEOUT(get(port(), "/health").status, 200, 3000);
        int limited = 0;
        for (int i = 0; i < 20; ++i) {
            const auto r = get(port(), "/health");
            if (r.status == 429) { ++limited; QCOMPARE(r.code(), QStringLiteral("RATE_LIMITED")); QCOMPARE(r.header("Retry-After"), QByteArray("1")); }
        }
        QVERIFY(limited >= 5);
        QTest::qWait(400);
        QCOMPARE(get(port(), "/health").status, 200);
    }

    // 默认设置要容得下 8 人同时导航：每个客户端会保持十几个连接。
    void manyClientsStayConnected() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start());
        std::vector<std::unique_ptr<QTcpSocket>> open;
        for (int i = 0; i < 8 * 15; ++i) {
            open.push_back(std::make_unique<QTcpSocket>());
            open.back()->connectToHost(QHostAddress::LocalHost, port());
            QVERIFY(open.back()->waitForConnected());
        }
        QTest::qWait(100);
        QCOMPARE(get(port(), "/datasets").status, 200);
    }

    // 核对刚放进来的大文件要读很久，这段时间其他地图照常使用；核对不通过的不会出现在列表里。
    void verifyingDoesNotBlockOthers() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QStringList problems;
        std::mutex lock;
        auto catalog = std::make_unique<server::DatasetCatalog>(dataDir(), [&](const QString& text) { const std::lock_guard<std::mutex> guard(lock); problems += text; });
        QCOMPARE(catalog->datasets()->size(), 1);
        const qint64 huge = 6LL << 30;  // 稀疏文件，不占磁盘空间
        QVERIFY(QDir().mkpath(dir_->filePath("huge/data")));
        QFile map(dir_->filePath("huge/data/map.sqlite")), manifest(dataDir() + "/city/manifest.json"), copy(dir_->filePath("huge/manifest.json"));
        QVERIFY(map.open(QIODevice::WriteOnly) && map.resize(huge) && manifest.open(QIODevice::ReadOnly) && copy.open(QIODevice::WriteOnly));
        auto json = QJsonDocument::fromJson(manifest.readAll()).object();
        auto files = json["files"].toArray();
        auto file = files[0].toObject();
        file["bytes"] = double(huge);
        files[0] = file;
        json["files"] = files;
        json["id"] = "huge";
        copy.write(QJsonDocument(json).toJson());
        copy.close();
        QTest::qWait(1100);  // 过了 1 秒才会重新扫描
        QVERIFY(QDir().rename(dir_->filePath("huge"), dataDir() + "/huge"));
        QElapsedTimer t;
        t.start();
        QCOMPARE(catalog->datasets()->size(), 1);
        QVERIFY2(t.elapsed() < 900, qPrintable(QString::number(t.elapsed())));
        t.restart();
        for (int i = 0; i < 100; ++i) QVERIFY(catalog->find("city") && !catalog->find("huge"));
        QVERIFY2(t.elapsed() < 200, qPrintable(QString::number(t.elapsed())));
        t.restart();
        catalog.reset();  // 停止服务时不必等核对完
        QVERIFY2(t.elapsed() < 1000, qPrintable(QString::number(t.elapsed())));
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(";")));
    }

    // 没有请求时也会核对新放进来的地图，第一个来取列表的人就能看到。
    void newMapsAreCheckedWithoutRequests() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QStringList problems;
        std::mutex lock;
        server::DatasetCatalog catalog(dataDir(), [&](const QString& text) { const std::lock_guard<std::mutex> guard(lock); problems += text; });
        QCOMPARE(catalog.datasets()->size(), 1);
        QVERIFY(publish("other", "2026.12.24", small_));
        QFile map(dataDir() + "/other/data/map.sqlite");  // 内容被改过，大小不变
        QVERIFY(map.setPermissions(QFile::ReadOwner | QFile::WriteOwner) && map.open(QIODevice::ReadWrite) && map.seek(map.size() - 1) && map.write("#", 1) == 1);
        map.close();
        const auto reported = [&] { const std::lock_guard<std::mutex> guard(lock); return problems.join(';'); };
        QTRY_VERIFY_WITH_TIMEOUT(reported().contains("other"), 6000);
        QCOMPARE(catalog.datasets()->size(), 1);
    }

    void publishingDoesNotDisturbRunningDownload() {
        QVERIFY(publish("city", "2026.12.24", large_));
        QVERIFY(start());
        const QByteArray oldSha = fileSha(dataDir() + "/city/data/map.sqlite");
        QTcpSocket slow;
        slow.setReadBufferSize(64 * 1024);
        slow.connectToHost(QHostAddress::LocalHost, port());
        QVERIFY(slow.waitForConnected());
        slow.write("GET /api/v1/datasets/city/file HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n");
        QVERIFY(slow.waitForReadyRead(3000));
        QByteArray received = slow.read(64 * 1024);
        QVERIFY(publish("city", "2026.12.25", small_));
        while (slow.state() == QAbstractSocket::ConnectedState || slow.bytesAvailable() > 0) {
            if (slow.bytesAvailable() == 0 && !slow.waitForReadyRead(3000)) break;
            received += slow.readAll();
        }
        QCOMPARE(QCryptographicHash::hash(parseReply(received).body, QCryptographicHash::Sha256).toHex(), oldSha);
        QTRY_COMPARE_WITH_TIMEOUT(get(port(), "/datasets/city/file").header("ETag"), '"' + fileSha(dataDir() + "/city/data/map.sqlite") + '"', 3000);
    }

    // ---------------- 客户端下载 ----------------
    void downloadsAndUpdates() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start([](auto& o) { o.token = kToken; }));
        auto storage = openStorage();
        QVERIFY(storage);
        const auto server = source(address() + "/api/v1/", kToken);
        QVERIFY(server);
        QCOMPARE(server->address(), address());
        contracts::StorageError error;
        const auto list = server->listPackages(nullptr, &error);
        QVERIFY2(error.isOk() && list.size() == 1, qPrintable(error.toString()));
        QCOMPARE(list.first().name, QStringLiteral("测试地图"));
        QStringList stages;
        contracts::StorageCallbacks callbacks;
        callbacks.progress = [&](int, const QString& stage) { stages.append(stage); };
        QVERIFY2(storage->offline().updateFromSource(*server, "city", {}, callbacks, nullptr, &error), qPrintable(error.toString()));
        QCOMPARE(fileSha(installedFile(*storage, "city")), fileSha(dataDir() + "/city/data/map.sqlite"));
        QVERIFY(stages.filter("MB").size() > 0);
        contracts::OfflinePackageInfo info;
        QVERIFY(storage->offline().packageInfo("city", &info));
        QVERIFY(info.hasCenter && info.hasBounds && info.formatVersion == 2 && info.features.contains("roads"));
        QCOMPARE(info.attribution, QStringLiteral("© OpenStreetMap contributors"));

        QVERIFY(publish("city", "2026.12.25", large_));
        QTest::qWait(1100);
        server->listPackages(nullptr, &error);
        contracts::PackageUpdatePlan plan;
        QVERIFY(storage->offline().updateFromSource(*server, "city", {}, {}, &plan, &error));
        QCOMPARE(plan.action, contracts::PackageUpdateAction::Update);
        // 服务端关闭后，已下载的数据照常可用。
        server_.reset();
        QCOMPARE(data::ImportedDataset(installedFile(*storage, "city")).findPois(QStringLiteral("停车场")).size(), 1);
    }

    void cancelThenResume() {
        QVERIFY(publish("city", "2026.12.24", large_));
        QVERIFY(start());
        auto storage = openStorage();
        const auto server = source(address());
        std::atomic_bool stop{false};
        contracts::StorageCallbacks callbacks;
        callbacks.progress = [&](int percent, const QString&) { if (percent >= 20) stop = true; };
        callbacks.cancelled = [&] { return stop.load(); };
        contracts::StorageError error;
        const contracts::PackageUpdateOptions options;
        QVERIFY(!storage->offline().updateFromSource(*server, "city", options, callbacks, nullptr, &error));
        QCOMPARE(error.code, StorageErrorCode::Cancelled);
        QVERIFY(installedFile(*storage, "city").isEmpty());
        const QString partial = storage->paths().cacheRoot + "/downloads/city/data/map.sqlite";
        const qint64 kept = QFileInfo(partial).size();
        QVERIFY(kept > 0 && kept < QFileInfo(dataDir() + "/city/data/map.sqlite").size());
        QVERIFY2(storage->offline().updateFromSource(*server, "city", options, {}, nullptr, &error), qPrintable(error.toString()));
        QCOMPARE(fileSha(installedFile(*storage, "city")), fileSha(dataDir() + "/city/data/map.sqlite"));
        QVERIFY(!QFileInfo::exists(partial));
        const QByteArray log = logText();
        QVERIFY2(log.contains(" 206 " + QByteArray::number(QFileInfo(installedFile(*storage, "city")).size() - kept)), log.constData());  // 只传剩余部分
    }

    void serverStopsMidwayThenResumes() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start());
        auto storage = openStorage();
        contracts::StorageError error;
        QVERIFY(storage->offline().updateFromSource(*source(address()), "city", {}, {}, nullptr, &error));
        const QByteArray oldSha = fileSha(installedFile(*storage, "city"));
        QVERIFY(publish("city", "2026.12.25", large_));
        QTest::qWait(1100);

        auto server = source(address());
        std::atomic_bool killed{false};
        contracts::StorageCallbacks callbacks;
        callbacks.progress = [&](int percent, const QString&) {
            if (percent >= 10 && !killed.exchange(true)) server_.reset();  // 真正停止服务端，而不是取消客户端
        };
        QVERIFY(!storage->offline().updateFromSource(*server, "city", {}, callbacks, nullptr, &error));
        QVERIFY(killed);
        QVERIFY2(error.code == StorageErrorCode::NetworkError || error.code == StorageErrorCode::Timeout, qPrintable(error.toString()));
        QCOMPARE(fileSha(installedFile(*storage, "city")), oldSha);  // 旧版本完好
        const qint64 kept = QFileInfo(storage->paths().cacheRoot + "/downloads/city/data/map.sqlite").size();
        QVERIFY(kept > 0 && kept < QFileInfo(dataDir() + "/city/data/map.sqlite").size());

        QVERIFY(!storage->offline().updateFromSource(*server, "city", {}, {}, nullptr, &error));  // 仍然连不上
        QCOMPARE(error.code, StorageErrorCode::NetworkError);
        QVERIFY(start());
        QVERIFY2(storage->offline().updateFromSource(*source(address()), "city", {}, {}, nullptr, &error), qPrintable(error.toString()));
        QCOMPARE(fileSha(installedFile(*storage, "city")), fileSha(dataDir() + "/city/data/map.sqlite"));
        QVERIFY(logText().contains(" 206 "));
    }

    void datasetReplacedBetweenListAndDownload() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start());
        auto storage = openStorage();
        const auto server = source(address());
        contracts::StorageError error;
        QCOMPARE(server->listPackages(nullptr, &error).size(), 1);
        QVERIFY(publish("city", "2026.12.25", large_));
        QVERIFY(!storage->offline().updateFromSource(*server, "city", {}, {}, nullptr, &error));
        QCOMPARE(error.code, StorageErrorCode::VersionConflict);
        QVERIFY(installedFile(*storage, "city").isEmpty());
        QTest::qWait(1100);
        QVERIFY2(storage->offline().updateFromSource(*server, "city", {}, {}, nullptr, &error), qPrintable(error.toString()));  // 自动重新获取列表
        QCOMPARE(fileSha(installedFile(*storage, "city")), fileSha(dataDir() + "/city/data/map.sqlite"));
    }

    void wrongTokenAndMissingServer() {
        QVERIFY(publish("city", "2026.12.24", small_));
        QVERIFY(start([](auto& o) { o.token = kToken; }));
        contracts::StorageError error;
        for (const QByteArray token : {QByteArray(), QByteArray("wrong-token-0123456789-abcdefghijklmnop")}) {
            QVERIFY(source(address(), token)->listPackages(nullptr, &error).isEmpty());
            QCOMPARE(error.code, StorageErrorCode::PermissionDenied);
            QVERIFY2(error.message.contains(QStringLiteral("令牌")) && !error.toString().contains("wrong-token"), qPrintable(error.toString()));
        }
        const QString gone = address();
        server_.reset();
        QVERIFY(source(gone)->listPackages(nullptr, &error).isEmpty());
        QCOMPARE(error.code, StorageErrorCode::NetworkError);
        QVERIFY(error.message.contains(QStringLiteral("没有运行")));
    }

    void silentOrForeignServer() {
        StubServer stub;
        contracts::StorageError error;
        QElapsedTimer t;
        t.start();
        QVERIFY(offThread([&, from = source(stub.address())] { return from->listPackages(nullptr, &error); }).isEmpty());  // 接受连接但不回复
        QCOMPARE(error.code, StorageErrorCode::Timeout);
        QVERIFY(t.elapsed() < 3000);

        stub.respond = [](const QByteArray&) { return StubServer::ok(R"({"status":"ok"})"); };
        offThread([&, from = source(stub.address())] { return from->listPackages(nullptr, &error); });
        QVERIFY(error.message.contains(QStringLiteral("不是 P1 地图服务器")));
        stub.respond = [](const QByteArray&) { return StubServer::ok(R"({"service":"p1-map-server","apiVersion":"2"})"); };
        offThread([&, from = source(stub.address())] { return from->listPackages(nullptr, &error); });
        QCOMPARE(error.code, StorageErrorCode::UnsupportedVersion);
        stub.respond = [](const QByteArray& r) { return r.contains("/health") ? StubServer::health() : StubServer::ok("<html>"); };
        offThread([&, from = source(stub.address())] { return from->listPackages(nullptr, &error); });
        QCOMPARE(error.code, StorageErrorCode::NetworkError);

        // 跳转不跟随，令牌不会到达另一个服务器。
        StubServer other;
        stub.respond = [&](const QByteArray&) { return "HTTP/1.1 302 Found\r\nLocation: " + other.address().toLatin1() + "/api/v1/health\r\nContent-Length: 0\r\n\r\n"; };
        offThread([&, from = source(stub.address(), kToken)] { return from->listPackages(nullptr, &error); });
        QVERIFY(!error.isOk());
        QVERIFY(other.requests.isEmpty());
    }

    void damagedOrUnsupportedDownloads() {
        const QByteArray payload(200000, 'm');
        const QByteArray sha = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
        int formatVersion = 2;
        double claimed = payload.size();
        QByteArray sent = payload;
        bool stall = false;
        StubServer stub;
        stub.respond = [&](const QByteArray& r) {
            if (r.contains("/health")) return StubServer::health();
            if (!r.contains("/file")) {
                const QJsonObject city{{"id", "city"}, {"version", "1.0.0"}, {"versionCode", 1}, {"format", "osm-sqlite"}, {"formatVersion", formatVersion},
                                       {"sizeBytes", claimed}, {"sha256", QString::fromLatin1(sha)}};
                const QJsonArray all{city, QJsonObject{{"id", "../bad"}}};
                return StubServer::ok(QJsonDocument(QJsonObject{{"datasets", all}}).toJson());
            }
            if (stall) return QByteArray("HTTP/1.1 200 OK\r\nETag: \"" + sha + "\"\r\nContent-Length: 1\r\n");  // 头都没发完
            return StubServer::ok(sent, "ETag: \"" + sha + "\"\r\n");
        };
        auto storage = openStorage();
        contracts::StorageError error;
        QStringList problems;
        QCOMPARE(offThread([&, from = source(stub.address())] { return from->listPackages(&problems, &error); }).size(), 1);
        QCOMPARE(problems.size(), 1);  // 不合法的编号被跳过

        sent[1000] = 'x';  // 长度一致、内容不同
        QVERIFY(!offThread([&, from = source(stub.address())] { return storage->offline().updateFromSource(*from, "city", {}, {}, nullptr, &error); }));
        QCOMPARE(error.code, StorageErrorCode::CorruptData);
        sent = payload.left(1000);  // 长度与列表不符
        QVERIFY(!offThread([&, from = source(stub.address())] { return storage->offline().updateFromSource(*from, "city", {}, {}, nullptr, &error); }));
        QCOMPARE(error.code, StorageErrorCode::NetworkError);
        stall = true;
        QVERIFY(!offThread([&, from = source(stub.address())] { return storage->offline().updateFromSource(*from, "city", {}, {}, nullptr, &error); }));
        QVERIFY2(error.code == StorageErrorCode::NetworkError || error.code == StorageErrorCode::Timeout, qPrintable(error.toString()));
        stall = false;

        sent = payload;  // SHA-256 正确，但不是能打开的地图
        contracts::PackageUpdateOptions options;
        options.acceptContent = [](const contracts::OfflinePackageInfo& staged, QString* problem) {
            *problem = data::datasetProblem(staged.rootPath + "/" + staged.files.first().path);
            return problem->isEmpty();
        };
        QVERIFY(!offThread([&, from = source(stub.address())] { return storage->offline().updateFromSource(*from, "city", options, {}, nullptr, &error); }));
        QCOMPARE(error.code, StorageErrorCode::UnsupportedVersion);

        stub.requests.clear();
        claimed = 9e15;  // 约 8 PB
        QVERIFY(!offThread([&, from = source(stub.address())] { return storage->offline().updateFromSource(*from, "city", {}, {}, nullptr, &error); }));
        QCOMPARE(error.code, StorageErrorCode::NoSpace);
        for (const auto& r : stub.requests) QVERIFY(!r.contains("/file"));  // 没有开始下载
        QVERIFY(installedFile(*storage, "city").isEmpty());
        QVERIFY(QDir(storage->paths().userPackageRoot).entryList(QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }

    void addressRules() {
        contracts::StorageError error;
        using Source = remote::HttpPackageSource;
        QCOMPARE(Source::fromAddress("127.0.0.1:8090", {})->address(), QStringLiteral("http://127.0.0.1:8090"));
        QCOMPARE(Source::fromAddress("https://maps.example/p1/api/v1/", {})->address(), QStringLiteral("https://maps.example/p1"));
        for (const QString bad : {QString(), QStringLiteral("ftp://a"), QStringLiteral("http://user:pass@a"), QStringLiteral("http://a/?t=1"), QStringLiteral("http://")})
            QVERIFY2(!Source::fromAddress(bad, {}, &error) && error.code == StorageErrorCode::InvalidArgument, qPrintable(bad));
        QVERIFY(!Source::fromAddress("http://a", "bad token", &error));
        for (const QString server : {"http://a", "HTTPS://a", "192.168.1.5:8090", "localhost:8090"}) QVERIFY2(Source::isServerAddress(server), qPrintable(server));
        for (const QString local : {"/srv/maps", "file:///srv", "./maps", "maps", ""}) QVERIFY2(!Source::isServerAddress(local), qPrintable(local));
        QVERIFY(Source::fromAddress("http://192.168.1.5:8090", kToken)->sendsTokenInClear());
        QVERIFY(!Source::fromAddress("http://192.168.1.5:8090", {})->sendsTokenInClear());
        QVERIFY(!Source::fromAddress("https://a", kToken)->sendsTokenInClear());
        QVERIFY(!Source::fromAddress("http://127.0.0.1:1", kToken)->sendsTokenInClear());
    }
};

QTEST_MAIN(MapServerTests)
#include "MapServerTests.moc"
