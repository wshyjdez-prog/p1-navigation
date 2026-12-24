#include "server/DatasetPublisher.h"

#include "data/import/DatasetRelease.h"
#include "pal/linux/storage/OfflinePackage.h"
#include "protocol/Protocol.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

namespace p1::server {

bool publishDataset(const PublishRequest& request, contracts::OfflinePackageInfo* published, QString* error) {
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
    if (QFileInfo::exists(target) && !request.replace) {
        if (!OfflinePackage::readManifest(target, &existing, &storageError))
            return fail(QStringLiteral("已有的 %1 无法读取，确认后可用 --replace 替换：%2").arg(target, storageError.message));
        if (contracts::relatePackageVersions(existing.version, existing.versionCode, request.version, 0) != contracts::PackageVersionRelation::Newer)
            return fail(QStringLiteral("版本 %1 不比已发布的 %2 新；确实需要时使用 --replace").arg(request.version, existing.version));
    }

    // 隐藏目录不会被服务端当成数据集。
    QTemporaryDir work(root.absoluteFilePath(QStringLiteral(".publish-XXXXXX")));
    if (!work.isValid()) return fail(QStringLiteral("无法在数据目录创建临时目录：%1").arg(work.errorString()));
    const QString copy = work.filePath(QLatin1String(protocol::kDatasetFilePath));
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
    if (!OfflinePackage::build(work.path(), target, spec, {}, true, &storageError))
        return fail(storageError.message);
    contracts::OfflinePackageInfo info;
    if (!OfflinePackage::readManifest(target, &info, &storageError)) return fail(storageError.message);
    if (published) *published = info;
    return true;
}

}  // namespace p1::server
