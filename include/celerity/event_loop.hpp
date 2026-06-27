#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "celerity/config.hpp"
#include "celerity/connection.hpp"
#include "celerity/file_descriptor.hpp"
#include "celerity/poller.hpp"
#include "celerity/router.hpp"
#include "celerity/thread_pool.hpp"
#include "celerity/waker.hpp"

namespace celerity {

// The single reactor. Owns the listening socket, the poller, and every live
// Connection. It performs all socket I/O on one thread and offloads request
// handling to the worker ThreadPool, receiving finished responses back through
// a Waker (self-pipe). This is the only object that mutates connection buffers
// while a connection is not in the Processing state.
class EventLoop {
public:
    EventLoop(const Config& config, Router& router, ThreadPool& pool);
    ~EventLoop();

    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;

    // Create, bind and listen the server socket. Returns false (logging the
    // reason) on failure.
    bool bind_and_listen();

    // Run until notify_stop() is called. Blocks the calling thread.
    void run();

    // Ask the loop to stop. Async-signal-safe: only stores an atomic and writes
    // one byte to the waker pipe, so it is safe to call from a signal handler.
    void notify_stop() noexcept;

    uint16_t bound_port() const { return bound_port_; }

private:
    // Event handlers (all run on the loop thread).
    void accept_new_connections();
    void on_client_readable(Connection& conn);
    void on_client_writable(Connection& conn);
    void drain_completions();
    void try_parse_and_dispatch(Connection& conn);
    void begin_write(Connection& conn);
    void close_connection(int fd);
    void sweep_idle_connections();
    void arm(Connection& conn, uint32_t interest);

    // Runs on a worker thread: route the parsed request, build the response into
    // the connection's write buffer, then signal completion back to the loop.
    void process_on_worker(Connection* conn);

    const Config& config_;
    Router& router_;
    ThreadPool& pool_;
    ParserLimits limits_;

    std::unique_ptr<Poller> poller_;
    FileDescriptor listen_fd_;
    Waker waker_;
    uint16_t bound_port_ = 0;

    std::unordered_map<int, std::unique_ptr<Connection>> connections_;

    // Completion queue: fds whose worker has finished building a response.
    std::mutex ready_mutex_;
    std::vector<int> ready_fds_;

    std::atomic<bool> running_{false};
    std::vector<PollEvent> events_;  // reused scratch buffer for poller.wait()
};

}  // namespace celerity
