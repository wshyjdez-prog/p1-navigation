// p1-map-server：无界面的地图服务。接口见 docs/server-api.md，部署见 docs/server-deployment.md。
#include "protocol/Protocol.h"
#include "server/MapServer.h"
#include "ui/common/MapFont.h"

#include <QCommandLineParser>
#include <QGuiApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include <csignal>
#include <cstdio>
#include <mutex>

#include <pthread.h>

int main(int argc, char** argv) {
    // 信号统一由主线程等待；须在创建任何线程之前屏蔽。
    sigset_t stopSignals;
    sigemptyset(&stopSignals);
    sigaddset(&stopSignals, SIGINT);
    sigaddset(&stopSignals, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &stopSignals, nullptr);
    std::signal(SIGPIPE, SIG_IGN);

    // 绘制文字需要 QGuiApplication；使用 Qt 自带的 offscreen 方式，不需要桌面。
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QCoreApplication::setApplicationName("p1-map-server");
    QCoreApplication::setOrganizationName("P1Linux");
    QCoreApplication::setApplicationVersion(QStringLiteral(P1_SERVER_VERSION));
    QCommandLineParser args;
    args.setApplicationDescription(QStringLiteral(
        "P1 地图服务端。默认只监听本机；监听其他地址前必须设置环境变量 P1_SERVER_TOKEN（至少 32 个字符）。"));
    args.addHelpOption();
    args.addVersionOption();
    const QString defaultData = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/datasets");
    args.addOption({"listen", QStringLiteral("监听的 IP 地址，默认 127.0.0.1。"), "address", "127.0.0.1"});
    args.addOption({"port", QStringLiteral("端口，默认 8090；0 表示由系统分配。"), "port", QString::number(p1::protocol::kDefaultPort)});
    args.addOption({"data-dir", QStringLiteral("地图数据目录，默认 %1。").arg(defaultData), "directory", defaultData});
    args.addOption({"cache-dir", QStringLiteral("底图缓存目录，默认为系统缓存目录；内容可随时重新生成。"), "directory"});
    args.addOption({"max-sessions", QStringLiteral("同时在线导航的上限，1 到 32，默认 8。"), "count", "8"});
    args.addOption({"requests-per-second", QStringLiteral("每个来源地址每秒的请求上限（瓦片另计），默认 50。放在反向代理后面时，所有客户端共用这个上限。"), "count", "50"});
    args.addOption({"quiet", QStringLiteral("不输出每个请求的日志。")});
    args.process(app);

    if (!p1::ui::hasChineseFont()) {
        std::fprintf(stderr, "无法启动：没有安装中文字体，地名会显示为方块。请安装 fonts-noto-cjk。\n");
        return 1;
    }
    QGuiApplication::setFont(p1::ui::defaultFont());

    p1::server::MapServerOptions options;
    options.http.address = args.value("listen").toStdString();
    bool portOk = false;
    options.http.port = args.value("port").toUShort(&portOk);
    if (!portOk) {
        std::fprintf(stderr, "端口不合法：%s\n", qPrintable(args.value("port")));
        return 2;
    }
    options.sessions.maxSessions = args.value("max-sessions").toInt();
    if (options.sessions.maxSessions < 1 || options.sessions.maxSessions > 32) {
        std::fprintf(stderr, "--max-sessions 必须在 1 到 32 之间\n");
        return 2;
    }
    options.requestsPerSecond = args.value("requests-per-second").toInt();
    if (options.requestsPerSecond < 1 || options.requestsPerSecond > 100000) {
        std::fprintf(stderr, "--requests-per-second 必须在 1 到 100000 之间\n");
        return 2;
    }
    options.dataDirectory = args.value("data-dir");
    options.cacheDirectory = args.value("cache-dir");
    options.token = qgetenv("P1_SERVER_TOKEN");
    qunsetenv("P1_SERVER_TOKEN");  // 不留给之后启动的子进程
    if (!args.isSet("quiet")) {
        options.log = [](const std::string& line) {
            static std::mutex mutex;
            std::lock_guard<std::mutex> lock(mutex);
            std::fprintf(stderr, "%s\n", line.c_str());
        };
    }
    if (!QFileInfo(options.dataDirectory).isDir())
        std::fprintf(stderr, "提示：数据目录 %s 不存在，用 p1-map-publish 发布地图后即可使用。\n", qPrintable(options.dataDirectory));
    const bool withToken = !options.token.isEmpty();
    const QString address = args.value("listen");
    p1::server::MapServer server(std::move(options));
    if (const auto problem = server.start()) {
        std::fprintf(stderr, "无法启动：%s\n", qPrintable(*problem));
        return 1;
    }
    std::printf("p1-map-server 正在监听 http://%s:%u%s（%s）\n", qPrintable(address.contains(':') ? "[" + address + "]" : address),
                unsigned(server.port()), p1::protocol::kApiPrefix, withToken ? "需要令牌" : "未设置令牌，仅限本机使用，不要放在反向代理后面");
    std::fflush(stdout);
    int received = 0;
    sigwait(&stopSignals, &received);
    server.stop();
    return 0;
}
