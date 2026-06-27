#include "celerity/server.hpp"

#include <signal.h>

#include <atomic>
#include <memory>

#include "celerity/logger.hpp"
#include "celerity/static_file_handler.hpp"

namespace celerity {

namespace {
// The signal handler can only touch async-signal-safe state, so it just forwards
// to the (single) running loop via this atomic pointer.
std::atomic<EventLoop*> g_signal_loop{nullptr};

extern "C" void handle_termination_signal(int /*signo*/) {
    EventLoop* loop = g_signal_loop.load(std::memory_order_acquire);
    if (loop) loop->notify_stop();  // async-signal-safe (atomic + write)
}
}  // namespace

Server::Server(Config config) : config_(std::move(config)) {
    Logger::instance().set_level(config_.log_level);

    pool_ = std::make_unique<ThreadPool>(config_.effective_workers());

    auto static_handler = std::make_shared<StaticFileHandler>(
        config_.public_dir, config_.max_static_file_bytes);
    router_.set_static_handler(std::move(static_handler));

    loop_ = std::make_unique<EventLoop>(config_, router_, *pool_);
}

Server::~Server() {
    g_signal_loop.store(nullptr, std::memory_order_release);
}

void Server::install_signal_handlers() {
    g_signal_loop.store(loop_.get(), std::memory_order_release);

    struct sigaction sa{};
    sa.sa_handler = handle_termination_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;  // no SA_RESTART: let blocking syscalls return EINTR
    ::sigaction(SIGINT, &sa, nullptr);
    ::sigaction(SIGTERM, &sa, nullptr);

    // Never get killed by writing to a closed socket; we detect EPIPE instead.
    struct sigaction ignore{};
    ignore.sa_handler = SIG_IGN;
    sigemptyset(&ignore.sa_mask);
    ::sigaction(SIGPIPE, &ignore, nullptr);
}

int Server::run() {
    if (!loop_->bind_and_listen()) {
        return 1;
    }
    install_signal_handlers();

    CELERITY_LOG(Info) << "Celerity HTTP Server ready; press Ctrl-C to stop";
    loop_->run();

    // Loop has exited: drain in-flight handler tasks, then return.
    pool_->stop();
    CELERITY_LOG(Info) << "shutdown complete";
    return 0;
}

void Server::stop() noexcept {
    if (loop_) loop_->notify_stop();
}

}  // namespace celerity
