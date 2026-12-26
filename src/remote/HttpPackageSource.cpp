#include "remote/HttpPackageSource.h"

#include "protocol/Protocol.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>

#include <algorithm>

namespace p1::remote {
using contracts::StorageError;
using contracts::StorageErrorCode;
using contracts::makeStorageError;
namespace {

constexpr qint64 kMaxJsonBytes = 4 * 1024 * 1024;
constexpr qint64 kReadBufferBytes = 1024 * 1024;  // 磁盘比网络慢时，不在内存里堆积
constexpr int kCancelPollMs = 100;

bool fail(StorageError* error, StorageErrorCode code, const QString& message, const QString& path = {}) {
    if (error) *error = makeStorageError(code, message, path);
    return false;
}

QString megabytes(qint64 bytes) { return QString::number(bytes / 1048576.0, 'f', 1); }

}  // namespace

HttpPackageSource::HttpPackageSource(std::shared_ptr<ApiClient> client, HttpSourceTimeouts timeouts)
    : client_(std::move(client)), timeouts_(timeouts) {}

bool HttpPackageSource::isServerAddress(const QString& text) {
    const QString t = text.trimmed();
    if (t.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) || t.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) return true;
    if (t.isEmpty() || t.contains(QLatin1String("://")) || t.startsWith(QLatin1Char('/')) || t.startsWith(QLatin1Char('.')) || t.startsWith(QLatin1Char('~'))) return false;
    // "192.168.1.5:8090"、"localhost:8090"：主机名后面跟着端口。
    const QUrl url(QStringLiteral("http://") + t);
    return url.isValid() && url.port() > 0 && !url.host().isEmpty();
}

std::shared_ptr<HttpPackageSource> HttpPackageSource::fromAddress(const QString& address, const QByteArray& token,
                                                                  StorageError* error, HttpSourceTimeouts timeouts) {
    auto client = ApiClient::create(address, token, error);
    return client ? std::shared_ptr<HttpPackageSource>(new HttpPackageSource(std::move(client), timeouts)) : nullptr;
}

QString HttpPackageSource::describe() const { return QStringLiteral("p1-map-server:%1").arg(address()); }

std::optional<protocol::DatasetOffer> HttpPackageSource::offer(const QString& id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& o : std::as_const(offers_)) if (o.package.id == id) return o;
    return std::nullopt;
}

bool HttpPackageSource::refresh(QStringList* problems, StorageError* error) const {
    try {
        ApiClient::Call call;
        call.timeoutMs = timeouts_.requestMs;
        call.path = QStringLiteral("/health");
        const QJsonObject health = QJsonDocument::fromJson(client_->request(call, cancelled_)).object();
        if (health.value(QLatin1String("service")).toString() != QLatin1String(protocol::kServiceName))
            return fail(error, StorageErrorCode::NetworkError, QStringLiteral("该地址不是 P1 地图服务器"));
        if (health.value(QLatin1String("apiVersion")).toString() != QLatin1String(protocol::kApiVersion))
            return fail(error, StorageErrorCode::UnsupportedVersion, QStringLiteral("服务器接口版本与本程序不一致，请更新程序"));
        call.path = QStringLiteral("/datasets");
        QVector<protocol::DatasetOffer> offers;
        QString problem;
        if (!protocol::parseDatasets(client_->request(call, cancelled_), &offers, problems, &problem)) return fail(error, StorageErrorCode::NetworkError, problem);
        std::lock_guard<std::mutex> lock(mutex_);
        offers_ = offers;
        return true;
    } catch (const RemoteError& e) {
        if (error) *error = e.toStorageError();
        return false;
    }
}

QVector<contracts::OfflinePackageInfo> HttpPackageSource::listPackages(QStringList* problems, StorageError* error) const {
    if (error) error->clear();
    if (problems) problems->clear();
    if (!refresh(problems, error)) return {};
    std::lock_guard<std::mutex> lock(mutex_);
    QVector<contracts::OfflinePackageInfo> packages;
    for (const auto& o : std::as_const(offers_)) packages.append(o.package);
    return packages;
}

bool HttpPackageSource::packageInfo(const QString& packageId, contracts::OfflinePackageInfo* info, StorageError* error) const {
    if (error) error->clear();
    auto lookup = [&] {
        const auto found = offer(packageId);
        if (found) *info = found->package;
        return found.has_value();
    };
    if (lookup()) return true;
    if (!refresh(nullptr, error)) return false;
    return lookup() || fail(error, StorageErrorCode::NotFound, QStringLiteral("服务器上没有这个地图"), packageId);
}

qint64 HttpPackageSource::readRange(const QString& packageId, const QString& relativePath, qint64 offset, QIODevice* destination,
                                    const contracts::StorageCallbacks& callbacks, int progressFrom, int progressTo,
                                    StorageError* error) const {
    if (error) error->clear();
    contracts::OfflinePackageInfo info;
    if (!packageInfo(packageId, &info, error)) return -1;
    // 地图本身，或列表中提供的某个差量；两者的续传与核对方式相同。
    contracts::OfflineFileInfo entry = info.files.first();
    QString resource = QStringLiteral("file");
    for (const auto& delta : info.files.first().deltas) {
        if (delta.path != relativePath) continue;
        entry.path = delta.path;
        entry.bytes = delta.bytes;
        entry.sha256 = delta.sha256;
        resource = delta.path;
    }
    if (!destination || relativePath != entry.path || offset < 0 || offset > entry.bytes) {
        fail(error, StorageErrorCode::InvalidArgument, QStringLiteral("下载参数不正确"), relativePath);
        return -1;
    }
    if (offset == entry.bytes) return 0;

    const QByteArray etag = '"' + entry.sha256.toLatin1() + '"';
    QNetworkRequest request = client_->networkRequest(QStringLiteral("/datasets/%1/%2").arg(packageId, resource));
    if (offset > 0) {
        request.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
        request.setRawHeader("If-Range", etag);
    }

    QNetworkAccessManager network;
    QEventLoop loop;
    std::unique_ptr<QNetworkReply> reply(network.get(request));
    reply->setReadBufferSize(kReadBufferBytes);

    qint64 written = 0;
    bool accepted = false;
    StorageError failure;
    auto stop = [&](StorageErrorCode code, const QString& message) {
        if (failure.isOk()) failure = makeStorageError(code, message, relativePath);
        if (reply->isRunning()) reply->abort();
        loop.quit();
    };
    QElapsedTimer sinceData;
    sinceData.start();

    // 响应头到达后确认：状态、内容版本、起点和长度都与请求一致，才开始写入。
    auto checkHeaders = [&] {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray current = reply->rawHeader("ETag");
        if (status != (offset > 0 ? 206 : 200) || current != etag) {
            if ((status == 200 || status == 206) && current != etag)
                stop(StorageErrorCode::VersionConflict, QStringLiteral("服务器上的地图刚刚更新，请重新检查更新后再下载"));
            else if (status == 200 || status == 206)
                stop(StorageErrorCode::NetworkError, QStringLiteral("服务器没有按续传位置返回数据"));
            return;  // 其他状态：等正文收完后读取错误说明
        }
        const QByteArray expected = "bytes " + QByteArray::number(offset) + "-" + QByteArray::number(entry.bytes - 1) + "/" + QByteArray::number(entry.bytes);
        if (offset > 0 && reply->rawHeader("Content-Range") != expected) return stop(StorageErrorCode::NetworkError, QStringLiteral("服务器没有按续传位置返回数据"));
        if (reply->header(QNetworkRequest::ContentLengthHeader).toLongLong() != entry.bytes - offset)
            return stop(StorageErrorCode::NetworkError, QStringLiteral("服务器返回的文件长度与列表不一致"));
        accepted = true;
    };
    int lastPermille = -1;
    auto drain = [&] {
        if (!accepted || !failure.isOk()) return;
        while (reply->bytesAvailable() > 0) {
            if (callbacks.cancelled && callbacks.cancelled()) return stop(StorageErrorCode::Cancelled, QStringLiteral("下载已取消"));
            const QByteArray block = reply->read(256 * 1024);
            if (block.isEmpty()) break;
            sinceData.restart();
            if (written + block.size() > entry.bytes - offset) return stop(StorageErrorCode::NetworkError, QStringLiteral("服务器返回的内容过长"));
            if (destination->write(block) != block.size()) return stop(StorageErrorCode::IoError, QStringLiteral("写入下载文件失败，请检查磁盘空间"));
            written += block.size();
        }
        if (callbacks.progress) {
            const qint64 done = offset + written;
            const int permille = int(done * 1000 / entry.bytes);  // 文字比百分比更细，下载大文件时能看到变化
            if (permille != lastPermille) {
                lastPermille = permille;
                callbacks.progress(progressFrom + int((progressTo - progressFrom) * done / entry.bytes),
                                   QStringLiteral("下载 %1 / %2 MB").arg(megabytes(done), megabytes(entry.bytes)));
            }
        }
    };
    QObject::connect(reply.get(), &QNetworkReply::metaDataChanged, &loop, [&] { sinceData.restart(); if (!accepted) checkHeaders(); });
    QObject::connect(reply.get(), &QNetworkReply::readyRead, &loop, drain);
    QObject::connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, &loop, [&] {
        if (*cancelled_ || (callbacks.cancelled && callbacks.cancelled())) stop(StorageErrorCode::Cancelled, QStringLiteral("下载已取消"));
        else if (sinceData.elapsed() > timeouts_.stalledMs)
            stop(StorageErrorCode::Timeout, QStringLiteral("服务器连续 %1 秒没有发送数据，已保留下载的部分，可再次点击继续").arg(timeouts_.stalledMs / 1000.0));
    });
    watch.start(kCancelPollMs);
    if (!reply->isFinished()) loop.exec();
    drain();
    if (failure.isOk() && !accepted) {
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        failure = status == 0 ? makeStorageError(StorageErrorCode::NetworkError, ApiClient::connectionProblem(reply->error()), relativePath)
                              : ApiClient::serverError(status, reply->readAll().left(kMaxJsonBytes)).toStorageError();
    }
    if (failure.isOk() && written < entry.bytes - offset)
        failure = makeStorageError(StorageErrorCode::NetworkError, QStringLiteral("下载中断，已保留下载的部分，可再次点击继续"), relativePath);
    if (!failure.isOk()) {
        if (failure.code == StorageErrorCode::VersionConflict) {
            std::lock_guard<std::mutex> lock(mutex_);
            offers_.clear();  // 下次重新获取列表
        }
        if (error) *error = failure;
        return -1;
    }
    return written;
}

}  // namespace p1::remote
