#include "data/import/DatasetRelease.h"

#include "FeatureRules.h"
#include "Sqlite.h"
#include "contracts/ImportedDataset.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace p1::data {
using namespace detail;
namespace {

// 在文件的原始字节里查找，跨读取块的内容也能找到。
bool containsBytes(const QString& path, const QByteArray& needle) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("无法读取数据文件");
    QByteArray window;
    while (true) {
        const QByteArray block = file.read(4 * 1024 * 1024);
        if (block.isEmpty()) {
            if (file.error() != QFileDevice::NoError) throw std::runtime_error("读取数据文件失败");
            return false;
        }
        window = window.right(needle.size() - 1) + block;
        if (window.contains(needle)) return true;
    }
}

}  // namespace

int supportedDatasetFormat() { return QString::fromLatin1(kCacheSchema).toInt(); }

void removeLocalTraces(const QString& datasetFile) {
    QString source;
    {
        Db db(datasetFile);
        QString text;
        {
            Statement query(db, "SELECT value FROM metadata WHERE key='summary'");
            if (!query.row()) throw std::runtime_error("数据文件缺少导入说明");
            text = query.text(0);
        }
        QJsonObject summary = QJsonDocument::fromJson(text.toUtf8()).object();
        if (summary.isEmpty()) throw std::runtime_error("数据文件的导入说明已损坏");
        source = summary.value(QLatin1String("sourcePath")).toString();
        summary.insert(QLatin1String("sourcePath"), QString());
        // secure_delete：旧内容用零覆盖，否则仍留在文件的空闲空间里。
        db.exec("PRAGMA journal_mode=DELETE; PRAGMA secure_delete=ON; BEGIN IMMEDIATE;");
        Statement update(db, "UPDATE metadata SET value=? WHERE key='summary'");
        update.text(1, QString::fromUtf8(QJsonDocument(summary).toJson(QJsonDocument::Compact)));
        update.insert();
        db.exec("COMMIT;");
    }
    // 源文件的完整路径和当前用户的主目录都不应再出现。只查完整路径，避免误伤正常网址里的片段。
    QStringList traces;
    if (!source.isEmpty()) traces.append(source);
    if (QDir::homePath().startsWith(QLatin1String("/home/"))) traces.append(QDir::homePath() + QLatin1Char('/'));
    for (const QString& trace : std::as_const(traces))
        if (containsBytes(datasetFile, trace.toUtf8())) throw std::runtime_error("数据文件仍包含本机路径，未发布");
}

DatasetRelease describeDataset(const QString& datasetFile) {
    const ImportedDataset dataset(datasetFile);
    const auto center = dataset.roadCenter();
    if (!center) throw std::runtime_error("数据文件没有道路，不能用于导航");
    DatasetRelease result;
    result.formatVersion = supportedDatasetFormat();  // roadCenter() 已确认版本一致
    result.center = *center;
    Db db(datasetFile, true);
    static constexpr std::pair<const char*, const char*> tables[] = {
        {"roads", "roads"}, {"pois", "pois"}, {"areas", "areas"}, {"turn_restrictions", "turnRestrictions"},
        {"node_access", "nodeAccess"}, {"traffic_signals", "trafficSignals"}, {"railways", "railways"}, {"building_heights", "buildingHeights"}};
    for (const auto& [table, feature] : tables)
        if (hasTable(db, table)) result.features.append(QLatin1String(feature));
    Statement extent(db, "SELECT min(min_lat),min(min_lon),max(max_lat),max(max_lon) FROM roads");
    if (!extent.row()) throw std::runtime_error("读取道路范围失败");
    result.bounds.minLat = extent.real(0); result.bounds.minLon = extent.real(1);
    result.bounds.maxLat = extent.real(2); result.bounds.maxLon = extent.real(3);
    result.bounds.valid = true;
    return result;
}

QString datasetProblem(const QString& datasetFile) {
    try {
        ImportedDataset(datasetFile).summary();
        return {};
    } catch (const std::exception& error) {
        return QStringLiteral("地图数据无法打开：%1").arg(QString::fromUtf8(error.what()));
    }
}

}  // namespace p1::data
