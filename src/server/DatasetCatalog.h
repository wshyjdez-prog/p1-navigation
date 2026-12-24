#pragma once
// 服务端可提供的地图：数据目录下的离线包（<目录>/<编号>/manifest.json + data/map.sqlite）。
// 列表来自目录扫描，请求中的编号只用来在列表里查找，从不拼成路径。
#include "contracts/StorageTypes.h"

#include <QHash>
#include <QString>
#include <QVector>

#include <chrono>
#include <functional>
#include <memory>
#include <mutex>

namespace p1::server {

class DatasetCatalog {
public:
    struct Entry {
        contracts::OfflinePackageInfo info;
        QString path;
        quint64 device = 0, inode = 0;
        qint64 modifiedNs = 0;
    };
    using Snapshot = std::shared_ptr<const QVector<Entry>>;

    // problem：某个目录不能提供时的说明（只写服务端日志），同一问题只报告一次。
    explicit DatasetCatalog(QString root, std::function<void(const QString&)> problem = {});

    // 当前列表，按编号排序。超过 1 秒重新扫描目录；新文件先核对大小和 SHA-256 再提供。
    // 核对需要读完整个文件，请在工作线程调用。线程安全。
    Snapshot datasets();
    std::optional<Entry> find(const QString& id);

    // 打开数据文件，并确认它仍是列表里的那一份；已被替换时重新扫描后再试一次。
    // 返回文件描述符（由调用方关闭），失败返回 -1。entry 更新为实际打开的那一份。
    int open(Entry* entry);

private:
    Snapshot scan();
    std::optional<Entry> check(const contracts::OfflinePackageInfo& info, QString* problem);

    QString root_;
    std::function<void(const QString&)> problem_;
    std::mutex mutex_;
    Snapshot current_;
    std::chrono::steady_clock::time_point scannedAt_{};
    QHash<QString, QString> verified_;  // 文件身份 → 已核对的 SHA-256
    QHash<QString, QString> reported_;
};

}  // namespace p1::server
