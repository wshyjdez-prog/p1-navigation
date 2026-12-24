#pragma once
// 把本机导入好的 SQLite 数据整理成服务端可提供的离线包：复制、清除本机信息、
// 统计实际范围与内容、计算 SHA-256，最后一次性替换旧版本。原文件不改动。
#include "contracts/StorageTypes.h"

#include <QString>

namespace p1::server {

struct PublishRequest {
    QString sourceFile;     // 导入得到的 *.sqlite
    QString dataDirectory;  // 服务端数据目录
    QString id, name;
    QString version;        // 例如 2026.12.24；必须比已发布的版本新
    bool replace = false;   // 允许用相同或更旧的版本替换
};

bool publishDataset(const PublishRequest& request, contracts::OfflinePackageInfo* published, QString* error);

}  // namespace p1::server
