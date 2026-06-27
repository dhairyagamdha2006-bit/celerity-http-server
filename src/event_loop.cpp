#include "celerity/event_loop.hpp"

#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <vector>

#include "celerity/http_response.hpp"
#include "celerity/logger.hpp"
#include "celerity/socket_util.hpp"

namespace celerity {

namespace {
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;  // macOS: rely on SIGPIPE being ignored
#endif

std::string format_peer(const sockaddr_storage& ss) {
    char host[NI_MAXHOST] = {0};
    char serv[NI_MAXSERV] = {0};
    if (::getnameinfo(reinterpret_cast<const sockaddr*>(&ss), sizeof(ss), host,
                      sizeof(host), serv, sizeof(serv),
                      NI_NUMERICHOST | NI_NUMERICSERV) == 0) {
        return std::string(host) + ":" + serv;
    }
    return "unknown";
}
}  // namespace

EventLoop::EventLoop(const Config& config, Router& router, ThreadPool& pool)
    : config_(config),
      router_(router),
      pool_(pool),
      limits_(ParserLimits::from(config)),
      poller_(Poller::create()) {
    events_.reserve(1024);
}

EventLoop::~EventLoop() {
    // Connections close their fds via RAII as the map is destroyed.
}

bool EventLoop::bind_and_listen() {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_PASSIVE;

    std::string port_str = std::to_string(config_.port);
    addrinfo* result = nullptr;
    int gai = ::getaddrinfo(config_.host.c_str(), port_str.c_str(), &hints, &result);
    if (gai != 0) {
        CELERITY_LOG(Error) << "getaddrinfo failed: " << ::gai_strerror(gai);
        return false;
    }

    FileDescriptor listen_fd;
    for (addrinfo* ai = result; ai != nullptr; ai = ai->ai_next) {
        int fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        FileDescriptor candidate(fd);

        int one = 1;
        ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

        if (::bind(fd, ai->ai_addr, ai->ai_addrlen) == 0) {
            listen_fd = std::move(candidate);
            break;
        }
    }
    ::freeaddrinfo(result);

    if (!listen_fd) {
        CELERITY_LOG(Error) << "could not bind " << config_.host << ":" << config_.port
                            << " (" << std::strerror(errno) << ")";
        return false;
    }

    if (::listen(listen_fd.get(), config_.backlog) != 0) {
        CELERITY_LOG(Error) << "listen() failed: " << std::strerror(errno);
        return false;
    }
    if (!set_nonblocking(listen_fd.get()) || !set_cloexec(listen_fd.get())) {
        CELERITY_LOG(Error) << "failed to configure listen socket";
        return false;
    }

    // Determine the actually-bound port (useful when config.port == 0).
    sockaddr_storage ss{};
    socklen_t len = sizeof(ss);
    if (::getsockname(listen_fd.get(), reinterpret_cast<sockaddr*>(&ss), &len) == 0) {
        if (ss.ss_family == AF_INET) {
            bound_port_ = ntohs(reinterpret_cast<sockaddr_in*>(&ss)->sin_port);
        } else if (ss.ss_family == AF_INET6) {
            bound_port_ = ntohs(reinterpret_cast<sockaddr_in6*>(&ss)->sin6_port);
        }
    }

    listen_fd_ = std::move(listen_fd);
    poller_->add(listen_fd_.get(), kReadable);
    poller_->add(waker_.read_fd(), kReadable);
    CELERITY_LOG(Info) << "listening on " << config_.host << ":" << bound_port_
                       << " backend=" << poller_->name()
                       << " workers=" << pool_.size();
    return true;
}

void EventLoop::arm(Connection& conn, uint32_t interest) {
    int fd = conn.fd();
    if (interest == kNone) {
        if (conn.in_poller_) {
            poller_->remove(fd);
            conn.in_poller_ = false;
        }
        return;
    }
    if (conn.in_poller_) {
        poller_->modify(fd, interest);
    } else {
        poller_->add(fd, interest);
        conn.in_poller_ = true;
    }
}

void EventLoop::accept_new_connections() {
    for (;;) {
        sockaddr_storage ss{};
        socklen_t len = sizeof(ss);
        int fd = ::accept(listen_fd_.get(), reinterpret_cast<sockaddr*>(&ss), &len);
        if (fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            if (errno == EINTR) continue;
            if (errno == EMFILE || errno == ENFILE) {
                CELERITY_LOG(Warn) << "accept: out of file descriptors";
                break;
            }
            break;
        }
        FileDescriptor client(fd);
        if (!set_nonblocking(fd) || !set_cloexec(fd)) {
            continue;  // client dropped (fd closed by RAII)
        }
        int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

        auto conn = std::make_unique<Connection>(std::move(client),
                                                 format_peer(ss), limits_);
        Connection& ref = *conn;
        connections_.emplace(fd, std::move(conn));
        arm(ref, kReadable);
        CELERITY_LOG(Debug) << "accepted " << ref.remote() << " fd=" << fd
                            << " conns=" << connections_.size();
    }
}

void EventLoop::on_client_readable(Connection& conn) {
    const std::size_t read_cap = limits_.max_request_line_bytes +
                                 limits_.max_header_bytes + limits_.max_body_bytes +
                                 1024;
    const int fd = conn.fd();
    char buf[16384];
    bool eof = false;
    for (;;) {
        ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n > 0) {
            if (conn.read_buf_.size() + static_cast<std::size_t>(n) > read_cap) {
                CELERITY_LOG(Warn) << "request exceeded buffer cap, closing "
                                   << conn.remote();
                conn.write_buf_ = HttpResponse::make_error(413, false).serialize();
                conn.write_offset_ = 0;
                conn.close_after_write_ = true;
                conn.state = ConnState::Writing;
                on_client_writable(conn);
                return;
            }
            conn.read_buf_.append(buf, static_cast<std::size_t>(n));
            conn.touch();
            continue;
        }
        if (n == 0) {  // peer half-closed its write side (sent FIN)
            eof = true;
            conn.peer_half_closed_ = true;
            break;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        close_connection(fd);  // ECONNRESET etc.
        return;
    }

    // A client may send a full request and then shut down its write side while
    // still waiting to read the response. So always try to dispatch whatever we
    // have buffered before acting on EOF.
    try_parse_and_dispatch(conn);

    if (eof) {
        // If no complete request could be parsed, the peer truncated mid-request
        // and nothing more is coming: close. (If a request was dispatched the
        // connection is now Processing/Writing and will close after responding,
        // because peer_half_closed_ forces keep-alive off.)
        auto it = connections_.find(fd);
        if (it != connections_.end() &&
            it->second->state == ConnState::ReadingRequest) {
            close_connection(fd);
        }
    }
}

void EventLoop::try_parse_and_dispatch(Connection& conn) {
    if (conn.state != ConnState::ReadingRequest) return;
    ParseStatus status = conn.parser().parse(conn.read_buf_);
    switch (status) {
        case ParseStatus::NeedMore:
            return;  // wait for more bytes
        case ParseStatus::Error: {
            int code = conn.parser().error_status();
            CELERITY_LOG(Debug) << "parse error " << code << " ("
                                << conn.parser().error_reason() << ") from "
                                << conn.remote();
            conn.write_buf_ = HttpResponse::make_error(code, false).serialize();
            conn.write_offset_ = 0;
            conn.close_after_write_ = true;
            conn.state = ConnState::Writing;
            on_client_writable(conn);
            return;
        }
        case ParseStatus::Complete: {
            conn.parse_consumed_ = conn.parser().consumed();
            conn.request_start_ = Connection::Clock::now();
            conn.state = ConnState::Processing;
            arm(conn, kNone);  // stop watching while a worker handles it
            Connection* ptr = &conn;
            pool_.post([this, ptr] { process_on_worker(ptr); });
            return;
        }
    }
}

void EventLoop::process_on_worker(Connection* conn) {
    // Runs on a worker thread. The loop guarantees this connection stays alive
    // and untouched while it is in the Processing state.
    const HttpRequest& req = conn->parser().request();
    const bool head = req.method == HttpMethod::Head;

    HttpResponse response = router_.route(req);

    bool keep_alive = response.keep_alive() && req.keep_alive;
    if (config_.max_requests_per_connection != 0 &&
        conn->requests_served_ + 1 >= config_.max_requests_per_connection) {
        keep_alive = false;
    }
    if (conn->peer_half_closed_) {
        keep_alive = false;  // peer can't send more requests; close after this one
    }
    response.keep_alive(keep_alive);

    if (Logger::instance().enabled(LogLevel::Debug)) {
        auto us = std::chrono::duration_cast<std::chrono::microseconds>(
                      Connection::Clock::now() - conn->request_start_)
                      .count();
        CELERITY_LOG(Debug) << "access " << req.method_text << " " << req.target
                            << " -> " << response.status() << " "
                            << response.body().size() << "b " << us << "us "
                            << conn->remote();
    }

    conn->write_buf_ = response.serialize(head);
    conn->write_offset_ = 0;
    conn->close_after_write_ = !keep_alive;

    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        ready_fds_.push_back(conn->fd());
    }
    waker_.notify();
}

void EventLoop::drain_completions() {
    std::vector<int> ready;
    {
        std::lock_guard<std::mutex> lock(ready_mutex_);
        ready.swap(ready_fds_);
    }
    for (int fd : ready) {
        auto it = connections_.find(fd);
        if (it == connections_.end()) continue;
        Connection& conn = *it->second;
        if (conn.state != ConnState::Processing) continue;
        conn.state = ConnState::Writing;
        on_client_writable(conn);  // attempt the write immediately
    }
}

void EventLoop::on_client_writable(Connection& conn) {
    while (conn.write_offset_ < conn.write_buf_.size()) {
        ssize_t n = ::send(conn.fd(), conn.write_buf_.data() + conn.write_offset_,
                           conn.write_buf_.size() - conn.write_offset_, kSendFlags);
        if (n > 0) {
            conn.write_offset_ += static_cast<std::size_t>(n);
            continue;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                arm(conn, kWritable);  // finish on the next writable event
                return;
            }
        }
        close_connection(conn.fd());  // EPIPE / ECONNRESET
        return;
    }

    // Full response written.
    if (conn.close_after_write_) {
        close_connection(conn.fd());
        return;
    }
    conn.requests_served_++;
    conn.reset_for_next_request();
    arm(conn, kReadable);
    // Handle any pipelined request bytes already buffered.
    if (!conn.read_buf_.empty()) {
        try_parse_and_dispatch(conn);
    }
}

void EventLoop::close_connection(int fd) {
    auto it = connections_.find(fd);
    if (it == connections_.end()) return;
    if (it->second->in_poller_) {
        poller_->remove(fd);
    }
    CELERITY_LOG(Debug) << "closing fd=" << fd
                        << " conns=" << (connections_.size() - 1);
    connections_.erase(it);  // Connection dtor closes the socket
}

void EventLoop::sweep_idle_connections() {
    if (config_.keep_alive_timeout_secs <= 0) return;
    auto now = Connection::Clock::now();
    auto timeout = std::chrono::seconds(config_.keep_alive_timeout_secs);
    std::vector<int> to_close;
    for (auto& [fd, conn] : connections_) {
        if (conn->state == ConnState::ReadingRequest &&
            now - conn->last_active() > timeout) {
            to_close.push_back(fd);
        }
    }
    for (int fd : to_close) {
        CELERITY_LOG(Debug) << "idle timeout fd=" << fd;
        close_connection(fd);
    }
}

void EventLoop::run() {
    running_.store(true);
    int sweep_interval_ms = 1000;
    if (config_.keep_alive_timeout_secs > 0) {
        sweep_interval_ms =
            std::min(1000, config_.keep_alive_timeout_secs * 1000);
    }

    while (running_.load()) {
        int n = poller_->wait(events_, sweep_interval_ms);
        if (!running_.load()) break;

        for (int i = 0; i < n; ++i) {
            const PollEvent ev = events_[i];

            if (ev.fd == listen_fd_.get()) {
                if (ev.flags & (kReadable | kError)) accept_new_connections();
                continue;
            }
            if (ev.fd == waker_.read_fd()) {
                waker_.drain();
                drain_completions();
                continue;
            }

            auto it = connections_.find(ev.fd);
            if (it == connections_.end()) continue;
            if (it->second->state == ConnState::Processing) continue;

            // Only read while we are actually reading a request. A hangup during
            // a write is left to the write path (send() will fail) so we don't
            // drop a response for a client that half-closed after sending.
            if (it->second->state == ConnState::ReadingRequest &&
                (ev.flags & (kReadable | kHangup))) {
                on_client_readable(*it->second);
            }
            it = connections_.find(ev.fd);
            if (it == connections_.end()) continue;
            if (ev.flags & kWritable && it->second->state == ConnState::Writing) {
                on_client_writable(*it->second);
            }
            it = connections_.find(ev.fd);
            if (it == connections_.end()) continue;
            if (ev.flags & kError) {
                close_connection(ev.fd);
            }
        }

        sweep_idle_connections();
    }

    // Graceful drain: stop accepting, then close everything we still own.
    CELERITY_LOG(Info) << "event loop stopping, closing " << connections_.size()
                       << " connection(s)";
    poller_->remove(listen_fd_.get());
    listen_fd_.reset();
    connections_.clear();
}

void EventLoop::notify_stop() noexcept {
    // Async-signal-safe: only an atomic store and a single write() to the pipe.
    running_.store(false);
    waker_.notify();
}

}  // namespace celerity
