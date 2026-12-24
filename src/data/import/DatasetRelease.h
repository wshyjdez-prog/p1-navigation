#pragma once
// 对外提供导入好的 SQLite 数据文件前的整理与说明；启用下载文件前的检查也在这里。
// 供发布工具与客户端使用，其他模块不需要了解文件内部的表。
#include "data/osmx/OsmxTypes.h"

#include <QPointF>
#include <QString>
#include <QStringList>

namespace p1::data {

struct DatasetRelease {
    int formatVersion = 0;
    QStringList features;  // roads/pois/areas/turnRestrictions/nodeAccess/railways/buildingHeights
    OsmxBounds bounds;     // 按道路实际分布统计，不用源文件头里的范围
    QPointF center;        // x=经度，y=纬度
};

// 本程序能打开的数据格式版本。
int supportedDatasetFormat();

// 清除只属于本机的信息（源文件的完整路径）。只能用于准备发布的副本，不要传入正在使用的文件。
// 之后逐字节检查，仍有残留时报错。失败时抛出 std::runtime_error。
void removeLocalTraces(const QString& datasetFile);

// 统计格式版本、内容、范围和默认位置。文件不可用或没有道路时抛出 std::runtime_error。
DatasetRelease describeDataset(const QString& datasetFile);

// 下载或安装后的检查：能否由本程序打开。返回空字符串表示可以，否则为可直接显示的原因。
QString datasetProblem(const QString& datasetFile);

}  // namespace p1::data
