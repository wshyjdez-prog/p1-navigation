#include "server/DatasetPublisher.h"

#include "data/import/DatasetRelease.h"
#include "pal/linux/storage/FileDelta.h"
#include "pal/linux/storage/OfflinePackage.h"
#include "pal/linux/storage/StorageIo.h"
#include "protocol/Protocol.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace p1::server {
namespace {

// 为 package 中的地图生成由 previous 更新的差量，并写进清单。返回没有生成的原因，可为空。
QString addDelta(const contracts::OfflinePackageInfo& previous, const QString& package) {
    contracts::StorageError error;
    contracts::OfflinePackageInfo info;
    if (!storage::OfflinePackage::readManifest(package, &info, &error)) return error.message;
    auto& file = info.files.first();
    if (previous.files.size() != 1 || previous.files.first().path != file.path) return QStringLiteral("已发布的版本不是地图数据");
    const auto& base = previous.files.first();
    if (base.sha256 == file.sha256) return {};  // 内容没变，不需要
    const QString basePath = previous.rootPath + QLatin1Char('/') + base.path;
    // 客户端手里的是清单所列的内容；服务端的旧文件若已被改动，差量对客户端没有用。
    if (storage::sha256File(basePath, nullptr, {}, 0, 100, &error) != base.sha256) return QStringLiteral("已发布的旧文件与清单不一致");

    contracts::OfflineFileDelta delta;
    delta.baseSha256 = base.sha256;
    delta.path = QStringLiteral("deltas/%1.zst").arg(base.sha256.left(16));
    const QString path = package + QLatin1Char('/') + delta.path;
    if (!storage::ensureDirectory(QFileInfo(path).absolutePath(), &error) ||
        !storage::makeFileDelta(basePath, package + QLatin1Char('/') + file.path, path, &error))
        return error.message;
    delta.sha256 = storage::sha256File(path, &delta.bytes, {}, 0, 100, &error);
    if (delta.sha256.isEmpty()) return error.message;
    if (delta.bytes > file.bytes / 2) {
        storage::removeTree(QFileInfo(path).absolutePath(), &error);
        return QStringLiteral("两版差别太大，差量省不了多少");
    }
    file.deltas = {delta};
    return storage::writeFileAtomic(info.manifestPath, storage::OfflinePackage::serializeManifest(info), &error) ? QString() : error.message;
}

}  // namespace

bool publishDataset(const PublishRequest& request, contracts::OfflinePackageInfo* published, QString* error, QString* warning) {
    using storage::OfflinePackage;
    auto fail = [error](const QString& message) {
        if (error) *error = message;
        return false;
    };
    QString reason;
    if (!OfflinePackage::isSafePackageId(request.id, &reason)) return fail(QStringLiteral("编号不合法：%1").arg(reason));
    if (request.version.isEmpty() || OfflinePackage::versionCodeFromString(request.version) <= 0)
        return fail(QStringLiteral("版本号不合法，请使用 2026.12.24 这样的格式"));
    if (!QFileInfo(request.sourceFile).isFile()) return fail(QStringLiteral("找不到数据文件：%1").arg(request.sourceFile));
    if (!QDir().mkpath(request.dataDirectory)) return fail(QStringLiteral("无法创建数据目录：%1").arg(request.dataDirectory));
    const QDir root(request.dataDirectory);
    const QString target = root.absoluteFilePath(request.id);

    contracts::StorageError storageError;
    contracts::OfflinePackageInfo existing;
    const bool replacing = QFileInfo::exists(target);
    const bool readable = replacing && OfflinePackage::readManifest(target, &existing, &storageError);
    if (replacing && !request.replace) {
        if (!readable)
            return fail(QStringLiteral("已有的 %1 无法读取，确认后可用 --replace 替换：%2").arg(target, storageError.message));
        if (contracts::relatePackageVersions(existing.version, existing.versionCode, request.version, 0) != contracts::PackageVersionRelation::Newer)
            return fail(QStringLiteral("版本 %1 不比已发布的 %2 新；确实需要时使用 --replace").arg(request.version, existing.version));
    }

    // 隐藏目录不会被服务端当成数据集。
    QTemporaryDir work(root.absoluteFilePath(QStringLiteral(".publish-XXXXXX")));
    if (!work.isValid()) return fail(QStringLiteral("无法在数据目录创建临时目录：%1").arg(work.errorString()));
    const QString content = work.filePath(QStringLiteral("content")), package = work.filePath(QStringLiteral("package"));
    const QString copy = content + QLatin1Char('/') + QLatin1String(protocol::kDatasetFilePath);
    QDir().mkpath(QFileInfo(copy).absolutePath());
    QFile source(request.sourceFile);
    if (!source.copy(copy)) return fail(QStringLiteral("复制数据失败：%1").arg(source.errorString()));
    QFile::setPermissions(copy, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther);

    contracts::PackageBuildSpec spec;
    try {
        data::removeLocalTraces(copy);
        const auto release = data::describeDataset(copy);
        spec.formatVersion = release.formatVersion;
        spec.features = release.features;
        spec.hasBounds = true;
        spec.minLat = release.bounds.minLat; spec.minLon = release.bounds.minLon;
        spec.maxLat = release.bounds.maxLat; spec.maxLon = release.bounds.maxLon;
        spec.hasCenter = true;
        spec.centerLat = release.center.y(); spec.centerLon = release.center.x();
    } catch (const std::exception& e) {
        return fail(QString::fromUtf8(e.what()));
    }
    spec.id = request.id;
    spec.name = request.name.isEmpty() ? request.id : request.name;
    spec.version = request.version;
    spec.format = QLatin1String(protocol::kDatasetFormat);
    spec.license = QStringLiteral("ODbL-1.0");
    spec.attribution = QStringLiteral("© OpenStreetMap contributors");
    if (!OfflinePackage::build(content, package, spec, {}, false, &storageError))
        return fail(storageError.message);
    storage::removeTree(content, &storageError);  // 已复制到 package，早些让出磁盘空间
    if (replacing) {
        const QString problem = readable ? addDelta(existing, package) : QStringLiteral("已发布的版本无法读取");
        if (warning) *warning = problem;
    }
    if (!storage::publishDirectory(package, target, true, &storageError)) return fail(storageError.message);
    contracts::OfflinePackageInfo info;
    if (!OfflinePackage::readManifest(target, &info, &storageError)) return fail(storageError.message);
    if (published) *published = info;
    return true;
}

}  // namespace p1::server
