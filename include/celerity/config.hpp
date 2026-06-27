#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace celerity {

// Runtime configuration for the server. Populated from defaults and overridden
// by command-line flags (see Config::from_args).
struct Config {
    std::string host = "0.0.0.0";   // bind address
    uint16_t port = 8080;           // listen port
    std::string public_dir = "public";  // root for static file serving

    // Number of worker threads in the request-processing pool. 0 means "auto"
    // (use the number of hardware threads). The single I/O reactor runs in
    // addition to these workers.
    std::size_t worker_threads = 0;

    int backlog = 1024;             // listen() backlog

    // Safety limits to bound per-connection memory and reject hostile clients.
    std::size_t max_request_line_bytes = 8 * 1024;     // request line cap
    std::size_t max_header_bytes = 32 * 1024;          // total header block cap
    std::size_t max_header_count = 100;                // max number of headers
    std::size_t max_body_bytes = 1 * 1024 * 1024;      // request body cap (1 MiB)
    std::size_t max_static_file_bytes = 16 * 1024 * 1024;  // largest file served

    // Idle keep-alive connections are closed after this many seconds.
    int keep_alive_timeout_secs = 30;

    // Maximum responses served on a single keep-alive connection (0 = unlimited).
    std::size_t max_requests_per_connection = 10000;

    std::string log_level = "info";  // trace|debug|info|warn|error

    // Parse argv into a Config. On `--help`/`-h` prints usage and sets
    // `show_help`. Returns false (with a message on stderr) on a bad flag.
    static bool from_args(int argc, char** argv, Config& out, bool& show_help);

    // Resolve worker_threads==0 to a concrete count.
    std::size_t effective_workers() const;

    static void print_usage(const char* prog);
};

}  // namespace celerity
