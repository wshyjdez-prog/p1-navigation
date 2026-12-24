#pragma once
// 从 p1-map-server 下载离线地图（X07 方案 B）：OfflineStore 的又一种来源，
// 版本比较、续传、校验和原子替换仍由 OfflineStore 完成。
//
// 所有函数都会等待网络，必须在工作线程调用；可被多个线程同时使用。
// 每个请求都有超时；下载在等待期间检查 callbacks.cancelled()，其余请求可用 cancelRequests() 取消。
#include "contracts/StorageAdapter.h"
#include "protocol/Protocol.h"
#include "remote/ApiClient.h"

#include <QByteArray>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace p1::remote {

struct HttpSourceTimeouts {
    int requestMs = 8000;    // 列表与服务状态：整个请求的时限
    int stalledMs = 30000;   // 下载：连续这么久没有收到数据即视为中断
};

class HttpPackageSource final : public contracts::PackageSourceReader {
public:
    // 地址规则见 ApiClient::create()。token 可为空；只放在请求头里，不写入日志和错误说明。
    static std::shared_ptr<HttpPackageSource> fromAddress(const QString& address, const QByteArray& token,
                                                          contracts::StorageError* error = nullptr,
                                                          HttpSourceTimeouts timeouts = {});
    static bool isServerAddress(const QString& text);  // 看起来是网络地址，而不是本地目录

    QString address() const { return client_->address(); }
    bool sendsTokenInClear() const { return client_->sendsTokenInClear(); }
    const std::shared_ptr<ApiClient>& client() const { return client_; }
    // 最近一次列表中的一项；没有时返回空。不访问网络。
    std::optional<protocol::DatasetOffer> offer(const QString& id) const;

    // 让正在进行和之后的请求尽快以 Cancelled 结束；可从任意线程调用，不可恢复，需要时重新创建对象。
    void cancelRequests() { *cancelled_ = true; }

    QString describe() const override;
    QVector<contracts::OfflinePackageInfo> listPackages(QStringList* problems = nullptr,
                                                        contracts::StorageError* error = nullptr) const override;
    bool packageInfo(const QString& packageId, contracts::OfflinePackageInfo* info,
                     contracts::StorageError* error = nullptr) const override;
    qint64 readRange(const QString& packageId, const QString& relativePath, qint64 offset, QIODevice* destination,
                     const contracts::StorageCallbacks& callbacks, int progressFrom, int progressTo,
                     contracts::StorageError* error = nullptr) const override;

private:
    HttpPackageSource(std::shared_ptr<ApiClient> client, HttpSourceTimeouts timeouts);
    bool refresh(QStringList* problems, contracts::StorageError* error) const;

    std::shared_ptr<ApiClient> client_;
    HttpSourceTimeouts timeouts_;
    ApiClient::Cancel cancelled_ = std::make_shared<std::atomic_bool>(false);
    mutable std::mutex mutex_;
    mutable QVector<protocol::DatasetOffer> offers_;  // 最近一次列表
};

}  // namespace p1::remote
