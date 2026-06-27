#pragma once

#include <memory>

#include "celerity/config.hpp"
#include "celerity/event_loop.hpp"
#include "celerity/router.hpp"
#include "celerity/thread_pool.hpp"

namespace celerity {

// Top-level server object: owns the thread pool, router, and event loop, wires
// in the static file handler, installs signal handlers for graceful shutdown,
// and runs the loop. Construct, optionally register routes via router(), then
// call run().
class Server {
public:
    explicit Server(Config config);
    ~Server();

    Router& router() { return router_; }

    // Bind, listen, and run until SIGINT/SIGTERM. Returns 0 on clean shutdown,
    // non-zero if the socket could not be bound.
    int run();

    // Stop the server (used by the signal handler; also callable by tests).
    void stop() noexcept;

private:
    void install_signal_handlers();

    Config config_;
    Router router_;
    std::unique_ptr<ThreadPool> pool_;
    std::unique_ptr<EventLoop> loop_;
};

}  // namespace celerity
