#include "FileDelta.h"

#include "StorageIo.h"

#include <QFile>

#include <zstd.h>

#include <memory>

#ifdef Q_OS_UNIX
#include <cerrno>
#include <fcntl.h>
#endif

namespace p1::storage {
namespace {

constexpr int kCompressionLevel = 10;

bool fail(StorageError* error, StorageErrorCode code, const QString& message, const QString& path) {
    if (error) *error = makeStorageError(code, message, path);
    return false;
}

// 只读映射；空文件不映射。
struct MappedFile {
    QFile file;
    const uchar* data = nullptr;
    size_t size = 0;
    bool open(const QString& path, StorageError* error) {
        file.setFileName(path);
        if (!file.open(QIODevice::ReadOnly))
            return fail(error, StorageErrorCode::IoError, QStringLiteral("无法打开文件: %1").arg(file.errorString()), path);
        size = size_t(file.size());
        if (size > 0 && !(data = file.map(0, file.size())))
            return fail(error, StorageErrorCode::IoError, QStringLiteral("无法映射文件: %1").arg(file.errorString()), path);
        return true;
    }
};

int windowLogFor(size_t bytes) {
    const int most = ZSTD_cParam_getBounds(ZSTD_c_windowLog).upperBound;
    int log = 10;
    while (log < most && (size_t(1) << log) < bytes) ++log;
    return log;
}

} // namespace

bool makeFileDelta(const QString& oldFile, const QString& newFile, const QString& delta, StorageError* error) {
    if (error) error->clear();
    MappedFile before, after;
    if (!before.open(oldFile, error) || !after.open(newFile, error)) return false;
    const std::unique_ptr<ZSTD_CCtx, decltype(&ZSTD_freeCCtx)> context(ZSTD_createCCtx(), ZSTD_freeCCtx);
    size_t code = context ? 0 : size_t(-1);
    const auto step = [&](size_t result) { if (!ZSTD_isError(code)) code = result; };
    if (context) {
        step(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_compressionLevel, kCompressionLevel));
        step(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_windowLog, windowLogFor(before.size + after.size)));
        step(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_enableLongDistanceMatching, 1));
        step(ZSTD_CCtx_setParameter(context.get(), ZSTD_c_checksumFlag, 1));
        step(ZSTD_CCtx_refPrefix(context.get(), before.data, before.size));
    }
    QByteArray packed;
    if (!ZSTD_isError(code)) {
        packed = QByteArray(qsizetype(ZSTD_compressBound(after.size)), Qt::Uninitialized);
        step(ZSTD_compress2(context.get(), packed.data(), size_t(packed.size()), after.data, after.size));
    }
    if (ZSTD_isError(code))
        return fail(error, StorageErrorCode::IoError, QStringLiteral("无法生成差量: %1").arg(QLatin1String(ZSTD_getErrorName(code))), newFile);
    packed.resize(qsizetype(code));
    return writeFileAtomic(delta, packed, error);
}

bool applyFileDelta(const QString& oldFile, const QString& delta, const QString& output, qint64 expectedBytes,
                    StorageError* error) {
    if (error) error->clear();
    MappedFile before, patch;
    if (!before.open(oldFile, error) || !patch.open(delta, error)) return false;
    if (expectedBytes <= 0 || ZSTD_getFrameContentSize(patch.data, patch.size) != static_cast<unsigned long long>(expectedBytes))
        return fail(error, StorageErrorCode::CorruptData, QStringLiteral("差量文件无效，或不是用于这份文件"), delta);

    QFile file(output);
    const auto discard = [&](StorageErrorCode code, const QString& message) {
        file.close();
        QFile::remove(output);
        return fail(error, code, message, output);
    };
    if (!file.open(QIODevice::ReadWrite | QIODevice::Truncate))
        return fail(error, StorageErrorCode::IoError, QStringLiteral("无法创建文件: %1").arg(file.errorString()), output);
#ifdef Q_OS_UNIX
    // 先真正占好空间：写映射内存时磁盘才满，程序会被系统终止，而不是得到错误码。
    if (const int problem = ::posix_fallocate(file.handle(), 0, off_t(expectedBytes)); problem != 0)
        return discard(problem == ENOSPC || problem == EDQUOT ? StorageErrorCode::NoSpace : StorageErrorCode::IoError,
                       problem == ENOSPC || problem == EDQUOT ? QStringLiteral("磁盘空间不足") : QStringLiteral("无法为文件分配空间"));
#else
    if (!file.resize(expectedBytes)) return discard(StorageErrorCode::NoSpace, QStringLiteral("无法为文件分配空间"));
#endif
    uchar* target = file.map(0, expectedBytes);
    const std::unique_ptr<ZSTD_DCtx, decltype(&ZSTD_freeDCtx)> context(ZSTD_createDCtx(), ZSTD_freeDCtx);
    if (!target || !context) return discard(StorageErrorCode::IoError, QStringLiteral("内存不足，无法合并差量"));
    size_t code = ZSTD_DCtx_refPrefix(context.get(), before.data, before.size);
    if (!ZSTD_isError(code))
        code = ZSTD_decompressDCtx(context.get(), target, size_t(expectedBytes), patch.data, patch.size);
    file.unmap(target);
    if (ZSTD_isError(code) || code != size_t(expectedBytes))
        return discard(StorageErrorCode::CorruptData, QStringLiteral("差量与本机的旧文件不匹配，或已损坏"));
    file.close();
    return true;
}

} // namespace p1::storage
