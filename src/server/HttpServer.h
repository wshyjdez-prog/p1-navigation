#pragma once
// p1-map-server 的 HTTP 层（Boost.Beast）：监听、连接数与大小限制、超时、文件分块发送。
// 不了解任何业务接口；请求交给 Handler，由工作线程执行，不占用网络线程。
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace p1::server {

// 一组互不影响的工作线程：例如路径规划很慢时，不会挡住底图和列表。
struct HttpLane {
    int threads = 2;
    int maxQueued = 32;    // 正在执行和等待的请求；超过时返回 503
    int timeoutMs = 10000; // 超时后请求被取消并返回 504；0 表示不限
};

struct HttpServerOptions {
    std::string address = "127.0.0.1";
    std::uint16_t port = 8090;          // 0 = 由系统分配（测试用）
    int networkThreads = 2;
    std::vector<HttpLane> lanes = {HttpLane{}};
    int maxConnections = 256;           // 每个客户端会保持 7 到 15 个连接
    std::uint32_t maxHeaderBytes = 8 * 1024;
    std::uint64_t maxBodyBytes = 64 * 1024;
    int idleTimeoutMs = 30000;          // 连接在这段时间内没有任何进展就关闭
};

struct HttpRequest {
    std::string method;
    std::string path;                   // 不含查询部分，未解码
    std::string query;
    std::string remoteAddress;
    std::string requestId;
    std::string body;
    std::vector<std::pair<std::string, std::string>> headers;  // 名称为小写
    // 客户端断开、超时或服务停止时置位；耗时的处理要经常检查，并抛出异常结束。
    std::shared_ptr<std::atomic_bool> cancelled;
    std::string_view header(std::string_view lowerCaseName) const;
};

// 已打开的文件片段。lease 在发送结束或连接断开时释放，用于统计同时下载数。
class FileSlice {
public:
    FileSlice(int descriptor, std::uint64_t offset, std::uint64_t length, std::shared_ptr<void> lease);
    ~FileSlice();
    FileSlice(const FileSlice&) = delete;
    FileSlice& operator=(const FileSlice&) = delete;
    // 读取下一块；返回读到的字节数，0 表示结束，-1 表示读取失败。
    long read(char* buffer, std::size_t capacity);
    std::uint64_t remaining() const { return remaining_; }
private:
    int descriptor_;
    std::uint64_t offset_, remaining_;
    std::shared_ptr<void> lease_;
};

struct HttpResponse {
    int status = 200;
    std::string contentType = "application/json; charset=utf-8";
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::shared_ptr<FileSlice> file;            // 非空时发送文件，忽略 body
    std::optional<std::uint64_t> contentLength; // HEAD：只写长度，不发送正文
    std::string route = "-";                    // 写入日志的接口名称，不含编号等请求内容
};

enum class HttpProblem { BadRequest, LengthRequired, BodyTooLarge, HeadersTooLarge, Busy, Timeout, Internal };

struct HttpLogEntry {
    std::string requestId, method, route;
    int status = 0;
    std::uint64_t bytes = 0;
    double milliseconds = 0;
    bool completed = true;  // false：客户端提前断开
};

struct HttpCallbacks {
    // 读完请求头、尚未读正文时调用（网络线程，必须很快）；返回响应即拒绝该请求。
    std::function<std::optional<HttpResponse>(const HttpRequest&)> admit;
    // 选择执行该请求的工作线程组（lanes 的下标）；可为空，表示都用第 0 组。
    std::function<std::size_t(const HttpRequest&)> lane;
    // 工作线程调用；抛出异常时返回 500（已超时则为 504），不泄露内容。
    std::function<HttpResponse(const HttpRequest&)> handle;
    // 由 HTTP 层自己发现的问题。
    std::function<HttpResponse(HttpProblem, const std::string& requestId)> problem;
    std::function<void(const HttpLogEntry&)> log;  // 可为空；网络线程调用
};

class HttpServer {
public:
    HttpServer(HttpServerOptions options, HttpCallbacks callbacks);
    ~HttpServer();
    // 失败时返回原因（端口被占用、地址无效等）。
    std::optional<std::string> start();
    // 关闭监听和所有连接，等待工作线程结束；可重复调用。
    void stop();
    std::uint16_t port() const;
    struct Impl;  // 仅供 HttpServer.cpp 使用
private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace p1::server
