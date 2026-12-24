#include "remote/ApiClient.h"

#include "protocol/Protocol.h"

#include <QDeadlineTimer>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPointer>

#include <algorithm>
#include <condition_variable>
#include <mutex>

namespace p1::remote {
using contracts::StorageErrorCode;

contracts::StorageError RemoteError::toStorageError() const {
    return contracts::makeStorageError(kind, QString::fromUtf8(what()));
}

ApiClient::ApiClient(QUrl base, QByteArray token) : base_(std::move(base)), token_(std::move(token)) {
    thread_.setObjectName(QStringLiteral("p1-api"));
    network_ = new QNetworkAccessManager;
    network_->moveToThread(&thread_);
    QObject::connect(&thread_, &QThread::finished, network_, &QObject::deleteLater);
    thread_.start();
}

ApiClient::~ApiClient() {
    thread_.quit();
    thread_.wait();
}

std::shared_ptr<ApiClient> ApiClient::create(const QString& address, const QByteArray& token, contracts::StorageError* error) {
    if (error) error->clear();
    auto fail = [error](const QString& message) {
        if (error) *error = contracts::makeStorageError(StorageErrorCode::InvalidArgument, message);
        return nullptr;
    };
    QString text = address.trimmed();
    if (!text.contains(QLatin1String("://"))) text.prepend(QLatin1String("http://"));
    QUrl url(text, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")))
        return fail(QStringLiteral("服务器地址不正确，请使用类似 http://127.0.0.1:8090 的地址"));
    if (!url.userInfo().isEmpty() || url.hasQuery() || url.hasFragment())
        return fail(QStringLiteral("服务器地址不能包含用户名、密码或参数；令牌请填在令牌栏"));
    if (std::any_of(token.begin(), token.end(), [](char c) { return c <= ' ' || c > '~'; }))
        return fail(QStringLiteral("令牌只能包含可见的 ASCII 字符，不能有空格或换行"));
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/'))) path.chop(1);
    if (!path.endsWith(QLatin1String(protocol::kApiPrefix))) path += QLatin1String(protocol::kApiPrefix);
    url.setPath(path);
    return std::shared_ptr<ApiClient>(new ApiClient(url, token));
}

QString ApiClient::address() const {
    QUrl url = base_;
    url.setPath(url.path().chopped(int(sizeof(protocol::kApiPrefix)) - 1));
    return url.toString();
}

bool ApiClient::sendsTokenInClear() const {
    if (token_.isEmpty() || base_.scheme() == QLatin1String("https")) return false;
    return base_.host() != QLatin1String("localhost") && !QHostAddress(base_.host()).isLoopback();
}

QNetworkRequest ApiClient::networkRequest(const QString& path, const QUrlQuery& query) const {
    QUrl url = base_;
    url.setPath(base_.path() + path);
    if (!query.isEmpty()) url.setQuery(query);
    QNetworkRequest request(url);
    // 不跟随跳转：否则令牌可能被带到别的服务器。
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    request.setRawHeader("Accept-Encoding", "identity");
    if (!token_.isEmpty()) request.setRawHeader("Authorization", "Bearer " + token_);
    return request;
}

QString ApiClient::connectionProblem(int error) {
    switch (error) {
    case QNetworkReply::ConnectionRefusedError: return QStringLiteral("服务器没有运行，或地址、端口不正确");
    case QNetworkReply::HostNotFoundError: return QStringLiteral("找不到该服务器地址");
    case QNetworkReply::RemoteHostClosedError: return QStringLiteral("服务器中途断开了连接");
    case QNetworkReply::SslHandshakeFailedError: return QStringLiteral("HTTPS 证书无法验证，已停止连接");
    case QNetworkReply::TimeoutError: return QStringLiteral("连接服务器超时");
    default: return QStringLiteral("网络连接失败");
    }
}

RemoteError ApiClient::serverError(int status, const QByteArray& body, const QByteArray& retryAfter) {
    // 正文可能不是本接口的格式，例如代理返回的网页。
    QString code, message;
    if (!protocol::parseError(body, &code, &message)) message = QStringLiteral("服务器返回了错误状态 %1").arg(status);
    StorageErrorCode kind = StorageErrorCode::NetworkError;
    switch (status) {
    case 400:
    case 422: kind = StorageErrorCode::InvalidArgument; break;
    case 401:
    case 403: kind = StorageErrorCode::PermissionDenied; break;
    case 404: kind = StorageErrorCode::NotFound; break;
    case 409:
    case 412: kind = StorageErrorCode::VersionConflict; break;
    case 429:
    case 503: kind = StorageErrorCode::Busy; break;
    case 504: kind = StorageErrorCode::Timeout; break;
    default: break;
    }
    const int wait = kind == StorageErrorCode::Busy ? std::clamp(retryAfter.toInt(), 1, 30) * 1000 : 0;
    return RemoteError(kind, message, code, wait);
}

QByteArray ApiClient::request(const Call& call, const Cancel& cancelled) const {
    // 两个线程共用；等待的一方先离开时，迟到的结果写在这里也无害。
    struct Shared {
        std::mutex lock;
        std::condition_variable done;
        bool finished = false, tooLarge = false;
        int status = 0, networkError = 0;
        QByteArray body, retryAfter;
        QPointer<QNetworkReply> reply;  // 只在网络线程使用
    };
    auto shared = std::make_shared<Shared>();
    QNetworkRequest request = networkRequest(call.path, call.query);
    request.setPriority(call.background ? QNetworkRequest::NormalPriority : QNetworkRequest::HighPriority);
    if (!call.jsonBody.isEmpty()) request.setHeader(QNetworkRequest::ContentTypeHeader, QByteArray("application/json"));
    QMetaObject::invokeMethod(network_, [network = network_, shared, request, body = call.jsonBody, maxBytes = call.maxBytes] {
        QNetworkReply* reply = body.isEmpty() ? network->get(request) : network->post(request, body);
        shared->reply = reply;
        QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [shared, reply, maxBytes](qint64 received, qint64) {
            if (received > maxBytes) { shared->tooLarge = true; reply->abort(); }
        });
        QObject::connect(reply, &QNetworkReply::finished, reply, [shared, reply] {
            {
                const std::lock_guard<std::mutex> lock(shared->lock);
                shared->status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                shared->networkError = int(reply->error());
                if (reply->isOpen()) shared->body = reply->readAll();  // 中止后已关闭
                shared->retryAfter = reply->rawHeader("Retry-After");
                shared->finished = true;
            }
            shared->done.notify_all();
            reply->deleteLater();
        });
    }, Qt::QueuedConnection);

    const QDeadlineTimer deadline(call.timeoutMs);
    std::unique_lock<std::mutex> lock(shared->lock);
    while (!shared->finished) {
        const bool stop = cancelled && cancelled->load();
        if (stop || deadline.hasExpired()) {
            lock.unlock();
            QMetaObject::invokeMethod(network_, [shared] { if (shared->reply) shared->reply->abort(); }, Qt::QueuedConnection);
            if (stop) throw RemoteError(StorageErrorCode::Cancelled, QStringLiteral("已取消"));
            throw RemoteError(StorageErrorCode::Timeout, QStringLiteral("服务器没有在 %1 秒内响应").arg(call.timeoutMs / 1000.0));
        }
        shared->done.wait_for(lock, std::chrono::milliseconds(50));
    }
    if (shared->tooLarge) throw RemoteError(StorageErrorCode::NetworkError, QStringLiteral("服务器返回的内容过大"));
    if (shared->status == 0) throw RemoteError(StorageErrorCode::NetworkError, connectionProblem(shared->networkError));
    if (shared->status < 200 || shared->status > 299) throw serverError(shared->status, shared->body, shared->retryAfter);
    if (shared->networkError != QNetworkReply::NoError) throw RemoteError(StorageErrorCode::NetworkError, connectionProblem(shared->networkError));
    return shared->body;
}

}  // namespace p1::remote
