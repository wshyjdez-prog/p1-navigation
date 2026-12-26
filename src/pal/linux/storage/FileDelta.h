#pragma once
// 单个大文件的二进制差量（zstd，以旧文件为前缀；DEC-20261226-1-map-delta-01 的 B2）。
// 旧文件 + 差量 = 与新文件逐字节相同的内容，因此清单里的 SHA-256 照常核对。
#include "contracts/StorageTypes.h"

#include <QString>

namespace p1::storage {

// 生成差量，写到 delta（覆盖）。只在发布时使用；内存约为地图的三分之一，另加文件映射。
bool makeFileDelta(const QString& oldFile, const QString& newFile, const QString& delta,
                   p1::contracts::StorageError* error);

// 还原到 output（覆盖）。expectedBytes 是新文件长度，与差量记录的不同就拒绝。
// 只检查差量自身的校验码；调用方仍须核对 output 的 SHA-256。失败时删除 output，旧文件不会改动。
// 执行期间不能取消：281 MB 的地图约 0.1 秒，内存紧张时数秒。
bool applyFileDelta(const QString& oldFile, const QString& delta, const QString& output,
                    qint64 expectedBytes, p1::contracts::StorageError* error);

} // namespace p1::storage
