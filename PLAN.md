# Celerity HTTP Server — Implementation Plan

A high-performance, concurrent HTTP/1.1 server in C++20 built on non-blocking
Linux sockets, an `epoll` event loop, and a worker thread pool.

## Design summary

- **One reactor, many workers.** A single event-loop thread owns *all* socket I/O
  (accept, non-blocking read, non-blocking write). It never blocks. When a full
  request has been parsed, the request is handed to a **worker thread pool** which
  does the actual work (routing, static-file reads, response construction). The
  finished response is handed back to the loop through a **self-pipe wakeup**, and
  the loop writes it out. This keeps expensive/blocking work off the event loop
  while still giving real concurrency.

- **Portable readiness layer.** `epoll` is Linux-only and this machine is macOS,
  so the readiness API sits behind a `Poller` interface with two backends:
  - `EpollPoller` (Linux, the primary/target implementation),
  - `KqueuePoller` (macOS/BSD, for local development + testing).
  Everything above the `Poller` (parser, router, connection state machine, thread
  pool) is platform-independent and identical on both.

- **Connection state machine.** Each connection is an explicit state machine
  (`ReadingRequest → Processing → Writing → {KeepAlive idle | Closing}`) instead of
  one giant blocking loop. Partial reads and partial writes are handled correctly.

- **Bounded buffers.** Request line, header block, header count, and body size are
  all capped to prevent unbounded memory growth from hostile/slow clients.

## Phases

1. [x] Repo skeleton + CMake.
2. [x] HTTP request / response / incremental parser (+ MIME, limits).
3. [x] Generic thread pool (task queue + futures + graceful drain).
4. [x] Poller abstraction (epoll + kqueue), RAII fd, self-pipe waker.
5. [x] Event loop + connection state machine (accept, read, write, keep-alive).
6. [x] Router + static file handler (path sanitization / traversal defense).
7. [x] Structured logging + config + graceful shutdown (SIGINT/SIGTERM).
8. [x] Server wiring + `main`.
9. [x] Tests (parser, response, router, path safety, thread pool, integration).
10. [x] Benchmark scripts (wrk + ab) and README table.
11. [x] README (architecture, design rationale, build/run/test/bench, resume bullets).
12. [x] Final verification: build, ctest, live curl, benchmark.

## Module map

| Component            | Header                         | Responsibility                                  |
|----------------------|--------------------------------|-------------------------------------------------|
| Config               | `config.hpp`                   | Runtime config + CLI parsing                    |
| Logger               | `logger.hpp`                   | Thread-safe structured logging                  |
| HttpRequest          | `http_request.hpp`             | Parsed request model                            |
| HttpResponse         | `http_response.hpp`            | Response model + serialization                  |
| HttpParser           | `http_parser.hpp`              | Incremental request parser (state machine)      |
| ThreadPool           | `thread_pool.hpp`              | Worker pool for request handling                |
| Router               | `router.hpp`                   | Method+path dispatch, falls back to static      |
| StaticFileHandler    | `static_file_handler.hpp`      | Safe static file serving                        |
| FileDescriptor       | `file_descriptor.hpp`          | RAII wrapper for fds                            |
| Poller / Epoll/Kqueue| `poller.hpp` (+ backends)      | Readiness notification abstraction              |
| Waker                | `waker.hpp`                    | Self-pipe cross-thread wakeup                   |
| Connection           | `connection.hpp`               | Per-connection state machine + buffers          |
| EventLoop            | `event_loop.hpp`               | The single reactor                              |
| Server               | `server.hpp`                   | Top-level wiring + lifecycle                    |
</content>
</invoke>
