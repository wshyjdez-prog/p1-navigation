#pragma once
// 在线地图与在线导航测试共用：测试城市、直接发送 HTTP 请求、启动服务端（测试进程内或独立进程）。
#include "contracts/ImportedDataset.h"
#include "data/import/OsmImportParser.h"
#include "protocol/Protocol.h"
#include "remote/HttpPackageSource.h"
#include "remote/RemoteMap.h"
#include "server/DatasetPublisher.h"
#include "server/MapServer.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtConcurrent/QtConcurrentRun>
#include <QtTest>

#include <mutex>

namespace p1::test {
inline constexpr char kToken[] = "online-test-token-0123456789-abcdefghi";
using Cancel = std::shared_ptr<std::atomic_bool>;
inline Cancel noCancel() { return std::make_shared<std::atomic_bool>(false); }

// n×n 的路网（约 100 米一格），含单行线、步道、水面、绿地、建筑、铁路和地点。
inline QByteArray cityOsm(int n, const QByteArray& extra = {}) {
    QByteArray xml = "<osm version=\"0.6\">", ways;  // 点必须全部写在路之前
    auto id = [n](int r, int c) { return QByteArray::number(1 + r * n + c); };
    for (int r = 0; r < n; ++r)
        for (int c = 0; c < n; ++c)
            xml += "<node id=\"" + id(r, c) + "\" lat=\"" + QByteArray::number(30.59 + r * 0.0009, 'f', 7) + "\" lon=\"" + QByteArray::number(114.30 + c * 0.00105, 'f', 7) + "\"/>";
    const char* kinds[] = {"residential", "secondary", "tertiary", "residential", "footway", "primary"};
    int way = 100;
    for (int r = 0; r < n; ++r) {
        ways += "<way id=\"" + QByteArray::number(++way) + "\">";
        for (int c = 0; c < n; ++c) ways += "<nd ref=\"" + id(r, c) + "\"/>";
        ways += QByteArray("<tag k=\"highway\" v=\"") + kinds[r % 6] + "\"/><tag k=\"name\" v=\"东西" + QByteArray::number(r) + "路\"/>" + (r % 6 == 3 ? "<tag k=\"oneway\" v=\"yes\"/>" : "") + "<tag k=\"maxspeed\" v=\"40\"/></way>";
    }
    for (int c = 0; c < n; ++c) {
        ways += "<way id=\"" + QByteArray::number(++way) + "\">";
        for (int r = 0; r < n; ++r) ways += "<nd ref=\"" + id(r, c) + "\"/>";
        ways += QByteArray("<tag k=\"highway\" v=\"") + kinds[(c + 2) % 6] + "\"/><tag k=\"name\" v=\"南北" + QByteArray::number(c) + "街\"/></way>";
    }
    int node = n * n + 100;
    auto area = [&](double lat, double lon, double size, const QByteArray& tags) {
        const int first = node;
        for (const auto& [dy, dx] : {std::pair{0., 0.}, {0., 1.}, {1., 1.}, {1., 0.}})
            xml += "<node id=\"" + QByteArray::number(node++) + "\" lat=\"" + QByteArray::number(lat + dy * size, 'f', 7) + "\" lon=\"" + QByteArray::number(lon + dx * size, 'f', 7) + "\"/>";
        ways += "<way id=\"" + QByteArray::number(++way) + "\">";
        for (int i : {0, 1, 2, 3, 0}) ways += "<nd ref=\"" + QByteArray::number(first + i) + "\"/>";
        ways += tags + "</way>";
    };
    area(30.5912, 114.3015, 0.0022, "<tag k=\"natural\" v=\"water\"/><tag k=\"name\" v=\"测试湖\"/>");
    area(30.5945, 114.3050, 0.0020, "<tag k=\"leisure\" v=\"park\"/><tag k=\"name\" v=\"测试公园\"/>");
    area(30.5925, 114.3065, 0.0004, "<tag k=\"building\" v=\"yes\"/><tag k=\"name\" v=\"测试大厦\"/>");
    for (int i = 0; i < 25; ++i)
        xml += "<node id=\"" + QByteArray::number(node++) + "\" lat=\"" + QByteArray::number(30.5905 + i * 0.0003, 'f', 7) + "\" lon=\"" + QByteArray::number(114.3012 + i * 0.0002, 'f', 7)
             + "\"><tag k=\"amenity\" v=\"" + (i % 2 ? "parking" : "fuel") + "\"/><tag k=\"name\" v=\"测试" + (i % 2 ? "停车场" : "加油站") + QByteArray::number(i) + "\"/></node>";
    // 与主路网不相连的小路，用于“没有路线”。
    xml += "<node id=\"900001\" lat=\"30.6400\" lon=\"114.3000\"/><node id=\"900002\" lat=\"30.6400\" lon=\"114.3010\"/>";
    ways += "<way id=\"90001\"><nd ref=\"900001\"/><nd ref=\"900002\"/><tag k=\"highway\" v=\"residential\"/></way>";
    return xml + extra + ways + "</osm>";
}

struct Reply { int status = 0; QByteArray body, head; QString code() const { return QJsonDocument::fromJson(body).object()["error"].toObject()["code"].toString(); } };
inline Reply send(quint16 port, const QByteArray& method, const QByteArray& path, const QByteArray& body = {}, const QByteArray& type = "application/json") {
    QTcpSocket s;
    s.connectToHost(QHostAddress::LocalHost, port);
    if (!s.waitForConnected(2000)) return {};
    QByteArray head = method + " /api/v1" + path + " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n";
    if (method == "POST") head += "Content-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n";
    s.write(head + "\r\n" + body);
    QByteArray all;
    while (s.waitForReadyRead(15000)) all += s.readAll();
    const int split = all.indexOf("\r\n\r\n");
    return {all.split(' ').value(1).toInt(), all.mid(split + 4), all.left(split)};
}
// 工作线程里调用，和界面的用法一致。
template <typename F> auto offThread(F f) {
    auto future = QtConcurrent::run(std::move(f));
    while (!future.isFinished()) QTest::qWait(5);
    return future.result();
}
struct ServerFixture {
    std::unique_ptr<QTemporaryDir> dir_;
    std::unique_ptr<server::MapServer> server_;
    std::unique_ptr<QProcess> process_;
    quint16 port_ = 0;
    std::mutex logLock_;
    QByteArray log_;

    QString data() const { return dir_->filePath("data"); }
    QString importCity(const QByteArray& osm, const QString& name = QStringLiteral("city")) {
        QFile f(dir_->filePath(name + ".osm"));
        if (!f.open(QIODevice::WriteOnly) || f.write(osm) != osm.size()) return {};
        f.close();
        const auto r = data::OsmImportParser(dir_->filePath("imports")).parse(f.fileName(), {}, {}, {});
        if (!r.ok) qWarning() << r.error;
        return r.cachePath;
    }
    bool publish(const QString& file, const QString& version = QStringLiteral("2026.12.24"), const QString& id = QStringLiteral("city")) {
        QString error;
        const bool ok = server::publishDataset({file, data(), id, QStringLiteral("测试城"), version, false}, nullptr, &error);
        if (!ok) qWarning() << error;
        return ok;
    }
    bool start(std::function<void(server::MapServerOptions&)> change = {}, bool waitReady = true) {
        server::MapServerOptions o;
        o.http.port = port_;
        o.dataDirectory = data();
        o.cacheDirectory = dir_->filePath("server-cache");
        o.requestsPerSecond = o.tilesPerSecond = 0;
        o.log = [this](const std::string& line) { const std::lock_guard<std::mutex> lock(logLock_); log_ += QByteArray::fromStdString(line) + '\n'; };
        if (change) change(o);
        server_ = std::make_unique<server::MapServer>(std::move(o));
        if (const auto problem = server_->start()) { qWarning() << *problem; return false; }
        port_ = server_->port();
        return !waitReady || QTest::qWaitFor([this] { return server_->mapsReady(); }, 20000);
    }
    QByteArray logText() { const std::lock_guard<std::mutex> lock(logLock_); return log_; }
    bool startProcess(const QString& dataDirectory, const QStringList& extra = {}) {
        process_ = std::make_unique<QProcess>();
        auto environment = QProcessEnvironment::systemEnvironment();
        for (const char* name : {"DISPLAY", "WAYLAND_DISPLAY", "QT_QPA_PLATFORM"}) environment.remove(QLatin1String(name));
        environment.insert("P1_SERVER_TOKEN", kToken);
        process_->setProcessEnvironment(environment);
        process_->setProcessChannelMode(QProcess::MergedChannels);
        process_->start(QStringLiteral(P1_MAP_SERVER), QStringList{"--port", QString::number(port_), "--data-dir", dataDirectory, "--cache-dir", dir_->filePath("server-cache")} + extra);
        QByteArray out;
        while (process_->waitForReadyRead(20000)) {
            out += process_->readAll();
            const auto match = QRegularExpression(":(\\d+)/api/v1").match(QString::fromUtf8(out));
            if (match.hasMatch()) { port_ = match.captured(1).toUShort(); return true; }
        }
        qWarning() << out;
        return false;
    }
    void stopProcess() { if (process_) { process_->terminate(); process_->waitForFinished(5000); process_.reset(); } }
    QString address() const { return QStringLiteral("http://127.0.0.1:%1").arg(port_); }

    std::shared_ptr<remote::RemoteMap> openRemote(const QString& id = QStringLiteral("city"), const QByteArray& token = {}) {
        auto source = remote::HttpPackageSource::fromAddress(address(), token);
        contracts::StorageError error;
        offThread([&] { return source->listPackages(nullptr, &error).size(); });
        const auto offer = source->offer(id);
        if (!offer || !offer->tiles) { qWarning() << error.toString(); return nullptr; }
        return std::make_shared<remote::RemoteMap>(source->client(), *offer, QPointF(114.304, 30.594));
    }

    void setUp() {
        dir_ = std::make_unique<QTemporaryDir>();
        qputenv("P1_STORAGE_DATA_DIR", dir_->filePath("client").toUtf8());
        qputenv("XDG_CACHE_HOME", dir_->filePath("cache").toUtf8());
        qunsetenv("P1_SERVER_TOKEN");
        port_ = 0;
        log_.clear();
    }
    void tearDown() { server_.reset(); stopProcess(); dir_.reset(); }
};

// 可以随时切断和恢复的网络：转发到真正的端口，并记下客户端发出的全部内容。须在有事件循环的线程使用。
class Relay final : public QTcpServer {
public:
    explicit Relay(quint16 target) {
        listen(QHostAddress::LocalHost);
        connect(this, &QTcpServer::newConnection, this, [this, target] {
            while (auto* a = nextPendingConnection()) {
                if (cut_) { a->abort(); a->deleteLater(); continue; }
                auto* b = new QTcpSocket(a);
                b->connectToHost(QHostAddress::LocalHost, target);
                connect(a, &QTcpSocket::readyRead, b, [this, a, b] { if (b->state() == QAbstractSocket::ConnectedState) forward(a, b); });
                a->setSocketOption(QAbstractSocket::LowDelayOption, 1);
                a->setProperty("batch", batch_);
                connect(b, &QTcpSocket::connected, a, [this, a, b] { b->setSocketOption(QAbstractSocket::LowDelayOption, 1); forward(a, b); });
                connect(b, &QTcpSocket::readyRead, a, [this, a, b] {
                    const auto bytes = b->readAll();
                    if (a->property("batch").toInt() != batch_) return;
                    a->write(bytes);
                    if (!cutAfter.isEmpty() && bytes.contains(cutAfter)) { cut_ = true; cutAfter.clear(); }  // 这份回答送达，之后的请求都失败
                });
                connect(b, &QTcpSocket::disconnected, a, [a] { a->disconnectFromHost(); });
                connect(a, &QTcpSocket::disconnected, a, &QObject::deleteLater);
                open_.append(a);
            }
        });
    }
    void cut() { cut_ = true; for (const auto& s : std::as_const(open_)) if (s) s->abort(); open_.clear(); }
    void restore() { cut_ = false; }
    bool isCut() const { return cut_; }
    // 已有的连接不断开，但从此收不到任何数据；新的连接正常。例如换了网络，或路由器忘记了这些连接。
    void stall() { ++batch_; }
    QByteArray sent;      // 客户端发出的全部字节
    QByteArray cutAfter;  // 服务端的回答中出现这段文字后立即断网
private:
    void forward(QTcpSocket* from, QTcpSocket* to) {
        if (cut_) return from->abort();
        const auto bytes = from->readAll();
        if (from->property("batch").toInt() != batch_) return;
        sent += bytes;
        to->write(bytes);
    }
    bool cut_ = false;
    int batch_ = 0;
    QVector<QPointer<QTcpSocket>> open_;
};

}  // namespace p1::test
