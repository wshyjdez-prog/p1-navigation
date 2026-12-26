#pragma once
// 服务端可提供的地图：数据目录下的离线包（<目录>/<编号>/manifest.json + data/map.sqlite）。
// 列表来自目录扫描，请求中的编号只用来在列表里查找，从不拼成路径。
#include "contracts/StorageTypes.h"

#include <QHash>
#include <QString>
#include <QVector>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>

namespace p1::server {

class DatasetCatalog {
public:
    // 磁盘上的一个文件，以及核对它时的身份；换成别的文件后不再相同。
    struct File {
        QString path;
        qint64 bytes = 0;
        QString sha256;
        quint64 device = 0, inode = 0;
        qint64 modifiedNs = 0;
    };
    struct Entry : File {
        contracts::OfflinePackageInfo info;  // 其中的 deltas 只保留核对过的
        QVector<File> deltas;                // 与 info.files.first().deltas 一一对应
    };
    using Snapshot = std::shared_ptr<const QVector<Entry>>;

    // problem：某个目录不能提供时的说明（只写服务端日志），同一问题只报告一次。
    explicit DatasetCatalog(QString root, std::function<void(const QString&)> problem = {});
    ~DatasetCatalog();
    DatasetCatalog(const DatasetCatalog&) = delete;
    DatasetCatalog& operator=(const DatasetCatalog&) = delete;

    // 当前列表，按编号排序。超过 1 秒重新扫描目录，没有请求时每 2 秒扫描一次；新文件先核对大小和 SHA-256 再提供。
    // 核对要读完整个文件，在后台线程进行：这里最多等 0.5 秒，没有核对完就先返回原来的列表。
    // 只有第一次调用会一直等到核对完成。线程安全。
    Snapshot datasets();
    std::optional<Entry> find(const QString& id);

    // 打开数据文件，并确认它仍是列表里的那一份；已被替换时重新扫描后再试一次。
    // 返回文件描述符（由调用方关闭），失败返回 -1：已经删除，或刚被替换、新文件还没有核对完。
    // entry 更新为实际打开的那一份。
    int open(Entry* entry);
    // 同上，打开由 baseSha256 更新的差量，file 得到它的说明；没有这个差量时返回 -1。
    int openDelta(const QString& id, const QString& baseSha256, File* file);

private:
    void work();
    // 以下三个只在后台线程调用。
    Snapshot scan();
    std::optional<Entry> check(const contracts::OfflinePackageInfo& info, QString* problem);
    // 填写 file 的身份并核对大小与 SHA-256；返回问题说明，没有问题时为空。
    QString checkFile(const QString& root, File* file, bool map);
    void forget();

    QString root_;
    std::function<void(const QString&)> problem_;
    std::mutex mutex_;                  // 保护 current_、scannedAt_、startedAt_、scanning_；核对文件时不持有
    std::condition_variable wake_, scanned_;
    Snapshot current_;
    std::chrono::steady_clock::time_point scannedAt_{}, startedAt_{};  // 上次扫描结束、最近一次扫描开始
    bool scanning_ = false;             // 后台正在扫描，或即将开始
    std::atomic_bool stopping_{false};
    QHash<QString, QString> verified_;  // 文件身份 → 已核对的 SHA-256；只在后台线程使用
    QHash<QString, QString> reported_;  // 同上
    std::thread worker_;                // 最后声明：其他成员都就绪后才开始
};

}  // namespace p1::server
