#include "server/HttpServer.h"

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/strand.hpp>
#include <boost/asio/thread_pool.hpp>
#include <boost/asio/write.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <random>
#include <stdexcept>
#include <thread>
#include <unordered_set>

#include <sys/socket.h>
#include <unistd.h>

namespace p1::server {
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;
using Clock = std::chrono::steady_clock;

std::string_view HttpRequest::header(std::string_view name) const {
    for (const auto& [key, value] : headers) if (key == name) return value;
    return {};
}

FileSlice::FileSlice(int descriptor, std::uint64_t offset, std::uint64_t length, std::shared_ptr<void> lease)
    : descriptor_(descriptor), offset_(offset), remaining_(length), lease_(std::move(lease)) {}
FileSlice::~FileSlice() { if (descriptor_ >= 0) ::close(descriptor_); }
long FileSlice::read(char* buffer, std::size_t capacity) {
    const std::size_t wanted = std::size_t(std::min<std::uint64_t>(capacity, remaining_));
    if (wanted == 0) return 0;
    ssize_t n;
    do n = ::pread(descriptor_, buffer, wanted, off_t(offset_)); while (n < 0 && errno == EINTR);
    if (n <= 0) return -1;  // 提前到文件末尾也是失败：长度已经写在响应头里
    offset_ += std::uint64_t(n);
    remaining_ -= std::uint64_t(n);
    return long(n);
}

namespace {
std::string newRequestId() {
    thread_local std::mt19937_64 random{std::random_device{}()};
    char text[17];
    std::snprintf(text, sizeof text, "%016llx", static_cast<unsigned long long>(random()));
    return text;
}
}  // namespace

// 连接和回调只保存 Impl 的裸指针：stop() 会先结束所有线程，尚未执行的回调随 io 一起销毁。
// 因此 io 必须最先析构，声明在连接会用到的成员之后。
struct HttpServer::Impl {
    Impl(HttpServerOptions o, HttpCallbacks c)
        : options(std::move(o)), callbacks(std::move(c)), acceptor(net::make_strand(io)) {
        for (const auto& lane : options.lanes) lanes.push_back(std::make_unique<Lane>(lane));
    }
    struct Lane {
        explicit Lane(const HttpLane& o) : options(o), workers(std::size_t(o.threads)) {}
        const HttpLane options;
        std::atomic_int queued{0};
        net::thread_pool workers;
    };

    HttpServerOptions options;
    HttpCallbacks callbacks;
    std::atomic_int connections{0};
    std::mutex runningLock;
    std::unordered_set<std::shared_ptr<std::atomic_bool>> running;  // 正在处理的请求，停止服务时取消
    std::atomic_bool stopping{false};
    std::uint16_t boundPort = 0;
    net::io_context io;
    tcp::acceptor acceptor;
    std::vector<std::unique_ptr<Lane>> lanes;
    std::vector<std::thread> threads;

    void accept();
};

namespace {
constexpr std::size_t kFileChunk = 64 * 1024;
}

// 一个连接；同一时刻只处理一个请求，支持保持连接。所有成员只在自己的 strand 上访问。
class Connection : public std::enable_shared_from_this<Connection> {
public:
    Connection(tcp::socket socket, HttpServer::Impl* server, bool overLimit)
        : stream_(std::move(socket)), server_(server), overLimit_(overLimit) {
        ++server_->connections;
        beast::error_code ignored;
        const auto endpoint = stream_.socket().remote_endpoint(ignored);
        if (!ignored) remote_ = endpoint.address().to_string();
        stream_.socket().set_option(tcp::no_delay(true), ignored);
    }
    ~Connection() { --server_->connections; }

    void start() {
        net::dispatch(stream_.get_executor(), [self = shared_from_this()] { self->readHeader(); });
    }

private:
    void timeout() { stream_.expires_after(std::chrono::milliseconds(server_->options.idleTimeoutMs)); }

    void readHeader() {
        parser_.emplace();
        parser_->header_limit(server_->options.maxHeaderBytes);
        parser_->body_limit(server_->options.maxBodyBytes);
        request_ = {};
        request_.requestId = newRequestId();
        request_.remoteAddress = remote_;
        timeout();
        http::async_read_header(stream_, buffer_, *parser_,
            [self = shared_from_this()](beast::error_code ec, std::size_t) { self->onHeader(ec); });
    }

    void onHeader(beast::error_code ec) {
        started_ = Clock::now();
        if (ec) {
            if (ec == http::error::header_limit) return reject(HttpProblem::HeadersTooLarge);
            if (ec == http::error::body_limit) return reject(HttpProblem::BodyTooLarge);
            // 其余解析错误才值得回复；断开、超时直接关闭。
            if (ec.category() == http::make_error_code(http::error::bad_method).category() &&
                ec != http::error::end_of_stream && ec != http::error::partial_message)
                return reject(HttpProblem::BadRequest);
            return close();
        }
        const auto& message = parser_->get();
        request_.method = std::string(message.method_string());
        const std::string target(message.target());
        const auto question = target.find('?');
        request_.path = target.substr(0, question);
        if (question != std::string::npos) request_.query = target.substr(question + 1);
        for (const auto& field : message) {
            std::string name(field.name_string());
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            request_.headers.emplace_back(std::move(name), std::string(field.value()));
        }
        keepAlive_ = message.keep_alive();
        if (overLimit_) return reject(HttpProblem::Busy);
        // 不接受分块传输：Boost 1.83 的分块解析缺少后来的加固。
        if (parser_->chunked()) return reject(HttpProblem::LengthRequired);
        if (auto refused = server_->callbacks.admit(request_)) {
            // 正文还没有读，不能继续使用这个连接。
            if (parser_->content_length().value_or(0) > 0) keepAlive_ = false;
            return send(std::move(*refused));
        }
        if (parser_->is_done()) return dispatch();
        timeout();
        http::async_read(stream_, buffer_, *parser_, [self = shared_from_this()](beast::error_code e, std::size_t) {
            if (e == http::error::body_limit) return self->reject(HttpProblem::BodyTooLarge);
            if (e) return self->close();
            self->dispatch();
        });
    }

    void reject(HttpProblem kind) {
        keepAlive_ = false;
        send(server_->callbacks.problem(kind, request_.requestId));
    }

    void dispatch() {
        request_.body = std::move(parser_->get().body());
        auto& lanes = server_->lanes;
        const std::size_t index = server_->callbacks.lane ? server_->callbacks.lane(request_) : 0;
        auto& lane = *lanes[std::min(index, lanes.size() - 1)];
        if (lane.queued.fetch_add(1) >= lane.options.maxQueued) {
            --lane.queued;
            return send(server_->callbacks.problem(HttpProblem::Busy, request_.requestId));
        }
        auto cancelled = request_.cancelled = std::make_shared<std::atomic_bool>(false);
        {
            const std::lock_guard<std::mutex> lock(server_->runningLock);
            server_->running.insert(cancelled);
            if (server_->stopping) *cancelled = true;
        }
        stream_.expires_never();  // 等待计算期间由下面的期限控制
        timedOut_ = std::make_shared<std::atomic_bool>(false);
        if (lane.options.timeoutMs > 0) {
            deadline_.expires_after(std::chrono::milliseconds(lane.options.timeoutMs));
            deadline_.async_wait([cancelled, timedOut = timedOut_](beast::error_code ec) {
                if (!ec) { *timedOut = true; *cancelled = true; }
            });
        }
        watchDisconnect(cancelled);
        net::post(lane.workers, [self = shared_from_this(), &lane, cancelled, timedOut = timedOut_] {
            HttpResponse response;
            try {
                if (*cancelled) throw std::runtime_error("cancelled");
                response = self->server_->callbacks.handle(self->request_);
            } catch (...) {
                response = self->server_->callbacks.problem(*timedOut ? HttpProblem::Timeout : HttpProblem::Internal, self->request_.requestId);
            }
            --lane.queued;
            {
                const std::lock_guard<std::mutex> lock(self->server_->runningLock);
                self->server_->running.erase(cancelled);
            }
            net::post(self->stream_.get_executor(), [self, r = std::move(response)]() mutable {
                self->deadline_.cancel();
                self->stopWatching();
                self->send(std::move(r));
            });
        });
    }

    // 计算期间没有别的读写操作：套接字变为可读而又读不到数据，说明客户端已经断开。
    void watchDisconnect(std::shared_ptr<std::atomic_bool> cancelled) {
        watching_ = true;
        stream_.socket().async_wait(tcp::socket::wait_read, [self = shared_from_this(), cancelled](beast::error_code ec) {
            self->watching_ = false;
            if (ec) return;
            char byte;
            const auto n = ::recv(self->stream_.socket().native_handle(), &byte, 1, MSG_PEEK | MSG_DONTWAIT);
            if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) *cancelled = true;
        });
    }
    void stopWatching() {
        beast::error_code ignored;
        if (watching_) stream_.socket().cancel(ignored);
    }

    void send(HttpResponse response) {
        response_ = std::move(response);
        sent_ = 0;
        const bool head = request_.method == "HEAD";
        const std::uint64_t length = response_.contentLength ? *response_.contentLength
                                     : response_.file        ? response_.file->remaining()
                                                             : response_.body.size();
        header_ = {};
        header_.version(11);
        header_.result(unsigned(response_.status));
        header_.set(http::field::server, "p1-map-server");
        header_.set("X-Request-Id", request_.requestId);
        header_.set("X-Content-Type-Options", "nosniff");
        if (response_.status != 304) {
            header_.set(http::field::content_type, response_.contentType);
            header_.content_length(length);
        }
        for (const auto& [name, value] : response_.headers) header_.set(name, value);
        header_.keep_alive(keepAlive_);
        if (head || response_.status == 304) {
            response_.file.reset();
            response_.body.clear();
        }
        serializer_.emplace(header_);
        timeout();
        http::async_write_header(stream_, *serializer_, [self = shared_from_this()](beast::error_code ec, std::size_t) {
            if (ec) return self->finish(false);
            self->sendBody();
        });
    }

    void sendBody() {
        if (!response_.file) {
            if (response_.body.empty()) return finish(true);
            timeout();
            net::async_write(stream_, net::buffer(response_.body), [self = shared_from_this()](beast::error_code ec, std::size_t n) {
                self->sent_ += n;
                self->finish(!ec);
            });
            return;
        }
        if (chunk_.empty()) chunk_.resize(kFileChunk);
        const long n = response_.file->read(chunk_.data(), chunk_.size());
        if (n == 0) return finish(true);
        if (n < 0) return finish(false);
        timeout();
        net::async_write(stream_, net::buffer(chunk_.data(), std::size_t(n)), [self = shared_from_this()](beast::error_code ec, std::size_t written) {
            self->sent_ += written;
            if (ec) return self->finish(false);
            self->sendBody();
        });
    }

    void finish(bool completed) {
        response_.file.reset();  // 立即归还下载名额，不等连接关闭
        if (server_->callbacks.log) {
            HttpLogEntry entry;
            entry.requestId = request_.requestId;
            entry.method = request_.method.empty() ? "-" : request_.method.substr(0, 16);
            entry.route = response_.route;
            entry.status = response_.status;
            entry.bytes = sent_;
            entry.milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - started_).count();
            entry.completed = completed;
            server_->callbacks.log(entry);
        }
        if (!completed || !keepAlive_ || server_->stopping) return close();
        readHeader();
    }

    void close() {
        // 先告诉对方不再发送，再短暂读掉剩余数据：直接关闭可能让对方收不到刚发出的错误说明。
        beast::error_code ignored;
        stream_.socket().shutdown(tcp::socket::shutdown_send, ignored);
        if (ignored || drained_) return;
        drained_ = true;
        stream_.expires_after(std::chrono::seconds(1));
        drain();
    }
    void drain() {
        if (chunk_.empty()) chunk_.resize(kFileChunk);
        stream_.async_read_some(net::buffer(chunk_), [self = shared_from_this()](beast::error_code ec, std::size_t n) {
            self->drainedBytes_ += n;
            if (!ec && self->drainedBytes_ < 1024 * 1024) self->drain();
        });
    }

    beast::tcp_stream stream_;
    HttpServer::Impl* server_;
    beast::flat_buffer buffer_;
    std::optional<http::request_parser<http::string_body>> parser_;
    http::response<http::empty_body> header_;
    std::optional<http::response_serializer<http::empty_body>> serializer_;
    HttpRequest request_;
    HttpResponse response_;
    std::vector<char> chunk_;
    std::string remote_;
    net::steady_timer deadline_{stream_.get_executor()};
    std::shared_ptr<std::atomic_bool> timedOut_;
    bool watching_ = false;
    Clock::time_point started_ = Clock::now();
    std::uint64_t sent_ = 0;
    std::size_t drainedBytes_ = 0;
    bool keepAlive_ = false, overLimit_ = false, drained_ = false;
};

void HttpServer::Impl::accept() {
    acceptor.async_accept(net::make_strand(io), [this](beast::error_code ec, tcp::socket socket) {
        if (stopping || ec == net::error::operation_aborted) return;
        if (!ec) {
            const int active = connections;
            // 超出上限的连接只用来回复“繁忙”；再多就直接关闭，避免回复本身耗尽资源。
            if (active < options.maxConnections * 2)
                std::make_shared<Connection>(std::move(socket), this, active >= options.maxConnections)->start();
        } else {
            // 例如文件描述符用尽：稍等再继续，避免空转。
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        accept();
    });
}

HttpServer::HttpServer(HttpServerOptions options, HttpCallbacks callbacks)
    : impl_(std::make_unique<Impl>(std::move(options), std::move(callbacks))) {}
HttpServer::~HttpServer() { stop(); }

std::optional<std::string> HttpServer::start() {
    beast::error_code ec;
    const auto address = net::ip::make_address(impl_->options.address, ec);
    if (ec) return "监听地址无效：" + impl_->options.address;
    const tcp::endpoint endpoint(address, impl_->options.port);
    impl_->acceptor.open(endpoint.protocol(), ec);
    if (!ec) impl_->acceptor.set_option(net::socket_base::reuse_address(true), ec);
    if (!ec) impl_->acceptor.bind(endpoint, ec);
    if (!ec) impl_->acceptor.listen(net::socket_base::max_listen_connections, ec);
    if (ec) return "无法监听 " + impl_->options.address + ":" + std::to_string(impl_->options.port) + "：" + ec.message();
    impl_->boundPort = impl_->acceptor.local_endpoint(ec).port();
    impl_->accept();
    for (int i = 0; i < impl_->options.networkThreads; ++i)
        impl_->threads.emplace_back([impl = impl_.get()] { impl->io.run(); });
    return std::nullopt;
}

void HttpServer::stop() {
    if (impl_->stopping.exchange(true)) return;
    net::post(impl_->acceptor.get_executor(), [impl = impl_.get()] { beast::error_code ignored; impl->acceptor.close(ignored); });
    {
        const std::lock_guard<std::mutex> lock(impl_->runningLock);
        for (const auto& cancelled : impl_->running) *cancelled = true;
    }
    for (auto& lane : impl_->lanes) lane->workers.join();
    impl_->io.stop();
    for (auto& thread : impl_->threads) thread.join();
    impl_->threads.clear();
}

std::uint16_t HttpServer::port() const { return impl_->boundPort; }
int HttpServer::connections() const { return impl_->connections; }

}  // namespace p1::server
