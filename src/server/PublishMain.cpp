// p1-map-publish：把导入好的 SQLite 数据放进服务端数据目录。
#include "server/DatasetPublisher.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDate>

#include <cstdio>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("p1-map-publish");
    QCoreApplication::setApplicationVersion(QStringLiteral(P1_SERVER_VERSION));
    QCommandLineParser args;
    args.setApplicationDescription(QStringLiteral("把导入好的地图数据（*.sqlite）发布到 p1-map-server 的数据目录。原文件不改动。"));
    args.addHelpOption();
    args.addVersionOption();
    args.addOption({"data-dir", QStringLiteral("服务端数据目录。"), "directory"});
    args.addOption({"source", QStringLiteral("导入得到的 SQLite 文件。"), "file"});
    args.addOption({"id", QStringLiteral("编号，只含字母、数字、- 和 _，例如 hubei。"), "id"});
    args.addOption({"name", QStringLiteral("显示名称，例如 湖北。"), "name"});
    args.addOption({"dataset-version", QStringLiteral("数据版本，默认为今天的日期。"), "version", QDate::currentDate().toString("yyyy.MM.dd")});
    args.addOption({"replace", QStringLiteral("允许用相同或更旧的版本替换已发布的数据。")});
    args.process(app);
    for (const char* required : {"data-dir", "source", "id"})
        if (args.value(required).isEmpty()) {
            std::fprintf(stderr, "缺少参数 --%s\n", required);
            return 2;
        }
    p1::server::PublishRequest request;
    request.dataDirectory = args.value("data-dir");
    request.sourceFile = args.value("source");
    request.id = args.value("id");
    request.name = args.value("name");
    request.version = args.value("dataset-version");
    request.replace = args.isSet("replace");
    p1::contracts::OfflinePackageInfo info;
    QString error, warning;
    if (!p1::server::publishDataset(request, &info, &error, &warning)) {
        std::fprintf(stderr, "发布失败：%s\n", qPrintable(error));
        return 1;
    }
    std::printf("已发布 %s（%s）v%s，%.1f MB\n范围：%.4f,%.4f – %.4f,%.4f\n内容：%s\nSHA-256：%s\n", qPrintable(info.name), qPrintable(info.id),
                qPrintable(info.version), info.totalBytes / 1048576.0, info.minLat, info.minLon, info.maxLat, info.maxLon,
                qPrintable(info.features.join(", ")), qPrintable(info.files.first().sha256));
    if (!info.files.first().deltas.isEmpty())
        std::printf("由上一版更新只需下载 %.1f MB\n", info.files.first().deltas.first().bytes / 1048576.0);
    else if (!warning.isEmpty())
        std::printf("没有生成更新包，客户端更新时会下载整份：%s\n", qPrintable(warning));
    return 0;
}
