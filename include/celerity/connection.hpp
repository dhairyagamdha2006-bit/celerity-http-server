#pragma once

#include <chrono>
#include <cstddef>
#include <string>

#include "celerity/file_descriptor.hpp"
#include "celerity/http_parser.hpp"

namespace celerity {

// Lifecycle states for a single client connection. The event loop advances a
// connection through these explicitly instead of using a blocking read/write
// loop, which is what lets one thread juggle thousands of connections.
//
//   ReadingRequest: accumulating + parsing bytes from the client
//   Processing:     a full request was parsed; handed to a worker thread
//   Writing:        sending the response (possibly across many writable events)
//   Closing:        scheduled to be torn down
enum class ConnState { ReadingRequest, Processing, Writing, Closing };

// Per-connection state. Owns the socket fd (RAII) and the read/write buffers.
// Data members are intentionally accessible: the EventLoop is the sole driver of
// a connection and treats this as its working set. A connection is only ever
// touched by one thread at a time (the loop, or a worker while in Processing).
class Connection {
public:
    using Clock = std::chrono::steady_clock;

    Connection(FileDescriptor fd, std::string remote, ParserLimits limits)
        : fd_(std::move(fd)),
          remote_(std::move(remote)),
          parser_(limits),
          last_active_(Clock::now()) {}

    int fd() const { return fd_.get(); }
    const std::string& remote() const { return remote_; }

    // Prepare to read the next request on a kept-alive connection: drop the bytes
    // consumed by the previous request, reset the parser, and clear the write
    // buffer. Any pipelined bytes already buffered are preserved at the front.
    void reset_for_next_request() {
        if (parse_consumed_ > 0 && parse_consumed_ <= read_buf_.size()) {
            read_buf_.erase(0, parse_consumed_);
        }
        parse_consumed_ = 0;
        parser_.reset();
        write_buf_.clear();
        write_offset_ = 0;
        peer_half_closed_ = false;
        state = ConnState::ReadingRequest;
        touch();
    }

    void touch() { last_active_ = Clock::now(); }
    Clock::time_point last_active() const { return last_active_; }

    HttpParser& parser() { return parser_; }

    // --- working buffers (driven by EventLoop) ---
    ConnState state = ConnState::ReadingRequest;
    std::string read_buf_;
    std::size_t parse_consumed_ = 0;  // bytes of read_buf_ used by current request
    std::string write_buf_;
    std::size_t write_offset_ = 0;    // how much of write_buf_ has been sent
    std::size_t requests_served_ = 0;
    bool close_after_write_ = false;  // close instead of keep-alive once written
    bool in_poller_ = false;          // currently registered with the poller?
    bool peer_half_closed_ = false;   // peer sent FIN on its write side (EOF)
    Clock::time_point request_start_; // when the current request began dispatch

private:
    FileDescriptor fd_;
    std::string remote_;
    HttpParser parser_;
    Clock::time_point last_active_;
};

}  // namespace celerity
