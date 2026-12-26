#include "server/DatasetCatalog.h"

#include "data/import/DatasetRelease.h"
#include "pal/linux/storage/OfflinePackage.h"
#include "pal/linux/storage/StorageIo.h"
#include "protocol/Protocol.h"

#include <QFile>

#include <algorithm>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace p1::server {
namespace {
void identify(const struct stat& s, DatasetCatalog::File* file) {
    file->device = quint64(s.st_dev);
    file->inode = quint64(s.st_ino);
    file->modifiedNs = qint64(s.st_mtim.tv_sec) * 1000000000 + s.st_mtim.tv_nsec;
}

// 打开文件，并确认它仍是核对过的那一个；否则返回 -1。
int openSame(const DatasetCatalog::File& file) {
    const int fd = ::open(QFile::encodeName(file.path).constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    struct stat s {};
    if (fd >= 0 && ::fstat(fd, &s) == 0 && S_ISREG(s.st_mode)) {
        DatasetCatalog::File opened;
        identify(s, &opened);
        if (opened.device == file.device && opened.inode == file.inode && opened.modifiedNs == file.modifiedNs && qint64(s.st_size) == file.bytes)
            return fd;
    }
    if (fd >= 0) ::close(fd);
    return -1;
}
}  // namespace

DatasetCatalog::DatasetCatalog(QString root, std::function<void(const QString&)> problem)
    : root_(std::move(root)), problem_(std::move(problem)), worker_([this] { work(); }) {}

DatasetCatalog::~DatasetCatalog() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    worker_.join();
}

DatasetCatalog::Snapshot DatasetCatalog::datasets() {
    std::unique_lock<std::mutex> lock(mutex_);
    const auto finished = [this] { return !scanning_; };
    const auto now = std::chrono::steady_clock::now();
    const bool old = now - scannedAt_ >= std::chrono::seconds(1);
    if (!scanning_ && (!current_ || old)) {
        scanning_ = true;
        startedAt_ = now;
        wake_.notify_all();
    }
    // 平时扫描只要几毫秒，稍等就能看到刚发布的地图。
    if (!current_) scanned_.wait(lock, finished);
    else if (old) scanned_.wait_until(lock, startedAt_ + std::chrono::milliseconds(500), finished);
    return current_;
}

void DatasetCatalog::work() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        // 没有请求时也定期查看：否则新地图等到有人请求才开始核对，那个人看到的还是旧列表。
        if (!wake_.wait_for(lock, std::chrono::seconds(2), [this] { return stopping_ || scanning_; })) {
            scanning_ = true;
            startedAt_ = std::chrono::steady_clock::now();
        }
        if (stopping_) return;
        lock.unlock();
        auto list = scan();
        lock.lock();
        current_ = std::move(list);
        scannedAt_ = std::chrono::steady_clock::now();
        scanning_ = false;
        scanned_.notify_all();
    }
}

std::optional<DatasetCatalog::Entry> DatasetCatalog::find(const QString& id) {
    const Snapshot list = datasets();
    for (const auto& entry : *list) if (entry.info.id == id) return entry;
    return std::nullopt;
}

void DatasetCatalog::forget() {
    std::lock_guard<std::mutex> lock(mutex_);
    scannedAt_ = {};
}

int DatasetCatalog::open(Entry* entry) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (const int fd = openSame(*entry); fd >= 0) return fd;
        forget();
        const auto refreshed = find(entry->info.id);
        if (!refreshed) return -1;
        *entry = *refreshed;
    }
    return -1;
}

int DatasetCatalog::openDelta(const QString& id, const QString& baseSha256, File* file) {
    for (int attempt = 0; attempt < 2; ++attempt) {
        const auto entry = find(id);
        if (!entry) return -1;
        const auto& offered = entry->info.files.first().deltas;
        const auto found = std::find_if(offered.begin(), offered.end(), [&](const auto& d) { return d.baseSha256 == baseSha256; });
        if (found == offered.end()) return -1;
        *file = entry->deltas[found - offered.begin()];
        if (const int fd = openSame(*file); fd >= 0) return fd;
        forget();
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
        auto entry = check(info, &problem);
        if (stopping_) return list;
        if (entry) list->append(*entry);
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
    const auto& map = info.files.first();
    Entry entry;
    entry.info = info;
    entry.path = info.rootPath + QLatin1Char('/') + map.path;
    entry.bytes = map.bytes;
    entry.sha256 = map.sha256;
    *problem = checkFile(info.rootPath, &entry, true);
    if (!problem->isEmpty()) return std::nullopt;

    auto& offered = entry.info.files.first().deltas;
    offered.clear();
    for (const auto& delta : map.deltas) {
        File file;
        file.path = info.rootPath + QLatin1Char('/') + delta.path;
        file.bytes = delta.bytes;
        file.sha256 = delta.sha256;
        // 差量有问题时只是不提供它，客户端改为下载整份。
        if (!checkFile(info.rootPath, &file, false).isEmpty()) continue;
        offered.append(delta);
        entry.deltas.append(file);
    }
    return entry;
}

QString DatasetCatalog::checkFile(const QString& root, File* file, bool map) {
    struct stat s {};
    if (::lstat(QFile::encodeName(file->path).constData(), &s) != 0 || !S_ISREG(s.st_mode) || !storage::isPathInsideCanonical(root, file->path))
        return QStringLiteral("数据文件不存在或不是普通文件");
    if (qint64(s.st_size) != file->bytes) return QStringLiteral("数据文件大小与清单不一致");
    identify(s, file);
    const QString identity = QStringLiteral("%1:%2:%3:%4").arg(file->device).arg(file->inode).arg(file->modifiedNs).arg(file->bytes);
    if (verified_.value(identity) == file->sha256) return {};
    contracts::StorageError error;
    contracts::StorageCallbacks callbacks;
    callbacks.cancelled = [this] { return stopping_.load(); };
    if (storage::sha256File(file->path, nullptr, callbacks, 0, 100, &error) != file->sha256) return QStringLiteral("数据文件的 SHA-256 与清单不一致");
    if (map)
        if (const QString reason = data::datasetProblem(file->path); !reason.isEmpty()) return reason;
    verified_.insert(identity, file->sha256);
    return {};
}

}  // namespace p1::server
