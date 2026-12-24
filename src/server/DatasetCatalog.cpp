#include "server/DatasetCatalog.h"

#include "data/import/DatasetRelease.h"
#include "pal/linux/storage/OfflinePackage.h"
#include "pal/linux/storage/StorageIo.h"
#include "protocol/Protocol.h"

#include <QFile>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace p1::server {
namespace {
void identify(const struct stat& s, DatasetCatalog::Entry* entry) {
    entry->device = quint64(s.st_dev);
    entry->inode = quint64(s.st_ino);
    entry->modifiedNs = qint64(s.st_mtim.tv_sec) * 1000000000 + s.st_mtim.tv_nsec;
}
}  // namespace

DatasetCatalog::DatasetCatalog(QString root, std::function<void(const QString&)> problem)
    : root_(std::move(root)), problem_(std::move(problem)) {}

DatasetCatalog::Snapshot DatasetCatalog::datasets() {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto now = std::chrono::steady_clock::now();
    if (!current_ || now - scannedAt_ >= std::chrono::seconds(1)) {
        current_ = scan();
        scannedAt_ = std::chrono::steady_clock::now();
    }
    return current_;
}

std::optional<DatasetCatalog::Entry> DatasetCatalog::find(const QString& id) {
    const Snapshot list = datasets();
    for (const auto& entry : *list) if (entry.info.id == id) return entry;
    return std::nullopt;
}

int DatasetCatalog::open(Entry* entry) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        const int fd = ::open(QFile::encodeName(entry->path).constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        struct stat s {};
        if (fd >= 0 && ::fstat(fd, &s) == 0 && S_ISREG(s.st_mode)) {
            Entry opened;
            identify(s, &opened);
            if (opened.device == entry->device && opened.inode == entry->inode && opened.modifiedNs == entry->modifiedNs &&
                qint64(s.st_size) == entry->info.totalBytes)
                return fd;
        }
        if (fd >= 0) ::close(fd);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            current_.reset();
        }
        const auto refreshed = find(entry->info.id);
        if (!refreshed) return -1;
        *entry = *refreshed;
    }
    return -1;
}

DatasetCatalog::Snapshot DatasetCatalog::scan() {
    auto list = std::make_shared<QVector<Entry>>();
    QStringList problems;
    QHash<QString, QString> reported;
    auto report = [&](const QString& key, const QString& text) {
        reported.insert(key, text);
        if (reported_.value(key) != text && problem_) problem_(text);
    };
    for (const auto& info : storage::OfflinePackage::scanPackageRoot(root_, contracts::PackageSource::Installed, &problems)) {
        QString problem;
        if (auto entry = check(info, &problem)) list->append(*entry);
        else report(info.id, QStringLiteral("数据集 %1 不提供：%2").arg(info.id, problem));
    }
    for (const auto& problem : problems) report(problem, problem);
    reported_ = reported;
    return list;
}

std::optional<DatasetCatalog::Entry> DatasetCatalog::check(const contracts::OfflinePackageInfo& info, QString* problem) {
    if (info.format != QLatin1String(protocol::kDatasetFormat) || info.files.size() != 1 ||
        info.files.first().path != QLatin1String(protocol::kDatasetFilePath)) {
        *problem = QStringLiteral("不是由 p1-map-publish 生成的地图数据");
        return std::nullopt;
    }
    Entry entry;
    entry.info = info;
    entry.path = info.rootPath + QLatin1Char('/') + info.files.first().path;
    struct stat s {};
    if (::lstat(QFile::encodeName(entry.path).constData(), &s) != 0 || !S_ISREG(s.st_mode) ||
        !storage::isPathInsideCanonical(info.rootPath, entry.path)) {
        *problem = QStringLiteral("数据文件不存在或不是普通文件");
        return std::nullopt;
    }
    if (qint64(s.st_size) != info.files.first().bytes) {
        *problem = QStringLiteral("数据文件大小与清单不一致");
        return std::nullopt;
    }
    identify(s, &entry);
    const QString identity = QStringLiteral("%1:%2:%3:%4").arg(entry.device).arg(entry.inode).arg(entry.modifiedNs).arg(qint64(s.st_size));
    if (verified_.value(identity) != info.files.first().sha256) {
        contracts::StorageError error;
        const QString actual = storage::sha256File(entry.path, nullptr, {}, 0, 100, &error);
        if (actual != info.files.first().sha256) {
            *problem = QStringLiteral("数据文件的 SHA-256 与清单不一致");
            return std::nullopt;
        }
        if (const QString reason = data::datasetProblem(entry.path); !reason.isEmpty()) {
            *problem = reason;
            return std::nullopt;
        }
        verified_.insert(identity, actual);
    }
    return entry;
}

}  // namespace p1::server
