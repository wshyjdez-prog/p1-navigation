#pragma once
// p1-map-server 的接口层：令牌、频率限制与 /api/v1 各接口。HTTP 细节见 HttpServer。
#include "server/HttpServer.h"
#include "server/NavigationSessions.h"

#include <QByteArray>
#include <QString>

#include <memory>
#include <optional>

namespace p1::server {

struct MapServerOptions {
    HttpServerOptions http;           // lanes 由 MapServer 按下面的设置填写
    QString dataDirectory;
    QString cacheDirectory;           // 瓦片缓存；空：系统缓存目录
    QByteArray token;                 // 空：不要求令牌（只允许监听本机地址）
    double requestsPerSecond = 50;    // 每个来源地址；允许短时间内连续 2 秒的量
    double tilesPerSecond = 200;      // 瓦片单独计数
    int maxDownloads = 4;
    int tileThreads = 4;
    int routeThreads = 2;
    int quickTimeoutMs = 10000, tileTimeoutMs = 15000, routeTimeoutMs = 60000;
    int maxMemoryMiB = 4096;          // 进程内存达到后暂不接受新的规划和导航
    SessionLimits sessions;
    // 日志一行一条，不含令牌、网址参数、数据集编号、位置或正文。可为空；任意线程调用。
    std::function<void(const std::string&)> log;
};

// 启动前检查地址与令牌的组合；返回不能启动的原因。
std::optional<QString> configurationProblem(const MapServerOptions& options);

class MapServer {
public:
    explicit MapServer(MapServerOptions options);
    ~MapServer();
    std::optional<QString> start();
    void stop();
    std::uint16_t port() const;
    // 所有地图连同 3D 建筑都已准备好（或失败）；测试与启动脚本用。
    bool mapsReady();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace p1::server
