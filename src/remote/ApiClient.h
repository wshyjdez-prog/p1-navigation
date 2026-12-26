#pragma once
// 访问 p1-map-server 的共用部分：地址与令牌、连接复用、超时、取消和错误说明。
// request() 会等待网络，只能在工作线程调用；可被多个线程同时使用。
#include "contracts/StorageTypes.h"

#include <QByteArray>
#include <QNetworkRequest>
#include <QString>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

#include <atomic>
#include <memory>
#include <stdexcept>

namespace p1::remote {

class Connections;

// what() 是可直接显示的中文说明，不含令牌。
class RemoteError final : public std::runtime_error {
public:
    RemoteError(contracts::StorageErrorCode kind, const QString& message, QString code = {}, int retryAfterMs = 0)
        : std::runtime_error(message.toStdString()), kind(kind), code(std::move(code)), retryAfterMs(retryAfterMs) {}
    const contracts::StorageErrorCode kind;
    const QString code;       // 服务端错误码，例如 "MAP_PREPARING"；网络问题时为空
    const int retryAfterMs;   // 大于 0：服务端建议稍后重试
    contracts::StorageError toStorageError() const;
};

class ApiClient final {
public:
    using Cancel = std::shared_ptr<std::atomic_bool>;

    // address 例如 "http://127.0.0.1:8090"，可省略 http:// 和结尾的 /api/v1。
    // 不接受带用户名、密码、参数或片段的地址。失败返回空并写明原因。
    static std::shared_ptr<ApiClient> create(const QString& address, const QByteArray& token, contracts::StorageError* error);
    ~ApiClient();

    struct Call {
        QString path;                 // 相对 /api/v1，例如 "/routes"
        QUrlQuery query;
        QByteArray jsonBody;          // 非空时用 POST
        int timeoutMs = 8000;         // 整个请求的时限；background 为真时，是连续没有进展的时限
        qint64 maxBytes = 4 * 1024 * 1024;
        bool background = false;      // 瓦片等可以让路的请求；网络慢时只要还在收数据就不放弃
        bool longPoll = false;        // 等待新事件，失败后调用者会重试；同一组连接不通时立即失败，不空等
    };
    // 返回成功（2xx）的正文；其他情况抛出 RemoteError。
    QByteArray request(const Call& call, const Cancel& cancelled) const;

    // 同一服务器和令牌、另一组连接：导航的请求不必排在底图后面。
    std::shared_ptr<ApiClient> separate() const { return std::shared_ptr<ApiClient>(new ApiClient(base_, token_)); }

    QString address() const;  // 不含 /api/v1
    // 令牌会以明文经过网络：不是 HTTPS，也不是本机地址。
    bool sendsTokenInClear() const;
    // 已带令牌、禁止跳转和 Cookie 的请求，供需要边收边写的下载使用。
    QNetworkRequest networkRequest(const QString& path, const QUrlQuery& query = {}) const;

    static QString connectionProblem(int networkError);  // QNetworkReply::NetworkError
    static RemoteError serverError(int status, const QByteArray& body, const QByteArray& retryAfter = {});

private:
    ApiClient(QUrl base, QByteArray token);
    QUrl base_;  // 以 /api/v1 结尾
    QByteArray token_;
    QThread thread_;
    Connections* connections_ = nullptr;  // 属于 thread_
};

}  // namespace p1::remote
