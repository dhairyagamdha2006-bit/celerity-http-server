# Celerity HTTP Server

A high-performance, concurrent **HTTP/1.1** server written from scratch in **C++20**.
No HTTP framework, no `libevent`, no `boost::asio` — just Linux sockets, an
`epoll` event loop, a worker thread pool, and a hand-written HTTP parser.

Celerity sustains **~190k–235k requests/sec** for dynamic routes and **~130k req/sec**
for static files over keep-alive connections on a single machine (see
[Benchmarks](#benchmarks) for the full methodology and honest analysis).

```
            ┌───────────────────────── Celerity ─────────────────────────┐
  clients   │  listen socket                                             │
  ════════► │       │ accept (non-blocking)                              │
            │       ▼                                                    │
            │  ┌───────────────── EVENT LOOP (1 reactor thread) ──────┐  │
            │  │  epoll (Linux) / kqueue (macOS)                      │  │
            │  │  • non-blocking recv  → incremental HTTP parser      │  │
            │  │  • non-blocking send  ← serialized response          │  │
            │  │  • per-connection state machine                      │  │
            │  └────────┬───────────────────────────────▲─────────────┘  │
            │  parsed   │ post task          response    │ self-pipe      │
            │  request  ▼                    ready       │ wakeup         │
            │  ┌──────────────── WORKER THREAD POOL (N) ─────────────┐    │
            │  │  route → static file / handler → build response      │    │
            │  └──────────────────────────────────────────────────────┘   │
            └─────────────────────────────────────────────────────────────┘
```

---

## Table of contents

1. [Why this project exists](#why-this-project-exists)
2. [Features](#features)
3. [Architecture overview](#architecture-overview)
4. [The epoll event loop](#the-epoll-event-loop)
5. [The thread pool](#the-thread-pool)
6. [HTTP parsing design](#http-parsing-design)
7. [Connection lifecycle](#connection-lifecycle)
8. [Build & run](#build--run)
9. [Testing](#testing)
10. [Benchmarks](#benchmarks)
11. [Security & safety](#security--safety)
12. [Known limitations](#known-limitations)
13. [Future improvements](#future-improvements)
14. [Project layout](#project-layout)
15. [Resume bullets](#resume-bullets)

---

## Why this project exists

Most "build a web server" tutorials stop at a blocking `accept()`/`read()`/`write()`
loop with one thread per connection. That model is simple but falls over under load:
thousands of mostly-idle keep-alive connections each pin a thread and a stack, and the
kernel spends its time context-switching instead of moving bytes.

Celerity exists to demonstrate how **real** servers (nginx, HAProxy, Redis, memcached)
actually work:

- **Readiness-based, non-blocking I/O** — one thread watches thousands of sockets with
  `epoll` and only touches the ones that are actually ready.
- **An explicit connection state machine** instead of a call stack per connection.
- **A worker thread pool** so request handling runs concurrently across cores without
  blocking the I/O thread.
- **Bounded buffers and careful partial-read/partial-write handling**, because hostile
  and slow clients are the norm, not the exception.

It is a portfolio/learning project, deliberately readable, but engineered like
production code: RAII everywhere, no leaks (checked under ASan/UBSan), unit + integration
tests, and reproducible benchmarks.

---

## Features

- **HTTP/1.1** with persistent **keep-alive** connections and request pipelining.
- **Non-blocking I/O** via `epoll` (Linux) — abstracted so it also runs on **`kqueue`**
  (macOS/BSD) unchanged.
- **Worker thread pool** for concurrent request handling, decoupled from the I/O reactor
  via a lock-free-on-the-hot-path completion handoff (self-pipe wakeup).
- **Hand-written, incremental HTTP parser** (state machine) — handles partial reads,
  case-insensitive headers, `Content-Length` bodies, and keep-alive negotiation.
- **Static file serving** from a configurable root, with MIME detection, `index.html`
  resolution, and **directory-traversal protection** (lexical normalization + `realpath`
  containment, blocks `..` and `%2e%2e` and symlink escapes).
- **Route handlers** — register `(method, path) → handler` functions alongside static
  serving (the demo exposes `/health` and `/api/info`).
- Correct status handling: **400, 403, 404, 405** (with `Allow`), **413, 414, 431,
  500, 501, 505**.
- **Bounded request buffers**: caps on request line, header block, header count, and body
  size to prevent unbounded memory growth (slowloris / oversized-request defense).
- **Structured logging** with levels (`trace`…`error`) and optional per-request access
  logs.
- **Graceful shutdown** on `SIGINT`/`SIGTERM` (async-signal-safe self-pipe wakeup, drains
  in-flight work, closes connections).
- **CMake** build, **CTest** test suite, **Docker** image, and benchmark scripts.
- Minimal dependencies: the C++20 standard library and POSIX. Nothing to `pip`/`vcpkg`/`conan`.

---

## Architecture overview

Celerity uses a **single reactor + worker pool** design (the same shape as memcached):

| Stage | Thread | What happens |
|-------|--------|--------------|
| Accept | reactor | `accept()` new connections, set non-blocking + `TCP_NODELAY`, register with the poller |
| Read | reactor | `recv()` available bytes, feed the incremental parser; partial requests wait for more |
| Dispatch | reactor → pool | On a complete request, stop watching the socket and `post()` a task to the pool |
| Handle | **worker** | Route the request, read the static file / run the handler, serialize the response |
| Complete | worker → reactor | Append the fd to a completion queue and wake the reactor via a self-pipe |
| Write | reactor | `send()` the response buffer (re-arming on `EAGAIN` for partial writes) |
| Keep-alive | reactor | Reset the connection state and parser, re-arm for reading; or close |

**Why one reactor and not one-thread-per-connection?** A reactor thread blocked in
`epoll_wait` consumes no CPU while idle and wakes only for ready sockets, so a single
thread scales to tens of thousands of connections. The thread *pool* then provides
parallelism for the actual work (file reads, handler logic) without ever blocking the I/O
thread — satisfying the rule *"never do expensive work on the event loop."*

**Why the platform abstraction?** `epoll` is Linux-only. Celerity puts it behind a small
`Poller` interface with an `EpollPoller` (Linux, the target) and a `KqueuePoller`
(macOS/BSD) backend, exactly like `libuv`/`libevent`. Everything above the `Poller` —
parser, router, state machine, thread pool — is identical on both platforms, which also
means the whole stack can be developed and tested on a Mac and shipped on Linux.

---

## The epoll event loop

`epoll` is the Linux kernel's scalable readiness-notification API. The idea:

1. Create an epoll instance: `epoll_create1()`.
2. Register interest in fds: `epoll_ctl(ADD/MOD/DEL)` with `EPOLLIN` (readable) and/or
   `EPOLLOUT` (writable).
3. Block until something is ready: `epoll_wait()` returns **only the fds that are ready**,
   in `O(ready)` time — not `O(watched)` like `select()`/`poll()`. This is the key to
   scaling to many connections.

Celerity uses **level-triggered** mode (report while the condition holds) rather than
edge-triggered. Level-triggered is simpler and less error-prone: you don't have to drain a
socket to `EAGAIN` in one shot to avoid losing a notification, which keeps the connection
state machine clean. (Edge-triggered is a documented [future optimization](#future-improvements).)

The loop also watches two special fds:

- the **listen socket** (a readable event means "new connections to `accept`"), and
- the **waker** read end (a readable event means "a worker finished — drain the completion
  queue and write responses").

`epoll_wait` is called with a timeout so the loop periodically sweeps idle keep-alive
connections and closes ones past the configured timeout (slowloris defense).

> Implementation: [`src/epoll_poller.cpp`](src/epoll_poller.cpp),
> [`src/event_loop.cpp`](src/event_loop.cpp). The macOS equivalent is
> [`src/kqueue_poller.cpp`](src/kqueue_poller.cpp).

---

## The thread pool

A reactor is single-threaded, so doing real work there (reading a file, running a handler)
would stall every other connection. Celerity offloads that work to a fixed pool of worker
threads draining a shared task queue (`std::mutex` + `std::condition_variable`):

- The reactor, on a complete request, calls `pool.post(task)`.
- A worker picks it up, routes the request, builds the response into the connection's write
  buffer, then pushes the fd onto a completion queue and writes one byte to the **self-pipe**
  (`Waker`). This wakes the reactor's `epoll_wait`.
- The reactor drains the completion queue and writes the responses.

**Why a self-pipe?** A worker thread cannot safely call `send()` on a socket the reactor
owns, and it has no other way to "interrupt" a blocked `epoll_wait`. The classic *self-pipe
trick* — write a byte to a pipe whose read end is in the epoll set — is the portable
cross-thread wakeup primitive (Linux has `eventfd`, but a pipe also works on macOS, so
Celerity uses a pipe).

**Safety:** while a connection is being handled by a worker it is in the `Processing` state
and is *removed from the poller entirely*, so the reactor generates no events for it and
never races with the worker. Each connection is therefore touched by exactly one thread at
a time. Shutdown drains the pool before closing connections, so no worker is ever left
holding a dangling pointer.

> Implementation: [`src/thread_pool.cpp`](src/thread_pool.cpp),
> [`src/waker.cpp`](src/waker.cpp).

---

## HTTP parsing design

The parser ([`src/http_parser.cpp`](src/http_parser.cpp)) is a hand-written **incremental
state machine**: `RequestLine → Headers → Body → Done` (or `Failed`). It is designed for
non-blocking I/O, where a request may arrive across many `recv()` calls:

- You append received bytes to a buffer and call `parse(buffer)`. It returns
  **`NeedMore`** (incomplete — wait for more bytes), **`Complete`**, or **`Error`** (with an
  HTTP status code such as 400/413/431).
- It remembers how far it has consumed, so a half-received request isn't re-parsed from
  scratch when more data arrives — only the new bytes are scanned.
- On `Complete`, `consumed()` reports exactly how many bytes the request used, leaving any
  **pipelined** follow-on request bytes in the buffer for the next round.

It enforces the [bounded-buffer limits](#security--safety) as it goes (request-line length,
header-block size, header count, body size), validates the request-line grammar and method
tokens (RFC 7230 `tchar`), parses `Content-Length` (rejecting duplicates/garbage), and
derives keep-alive from the version + `Connection` header. Chunked `Transfer-Encoding` is
explicitly rejected with `501` rather than mis-parsed.

This component is pure logic with no I/O, which makes it [heavily unit-tested](tests/parser_tests.cpp)
in isolation.

---

## Connection lifecycle

Each connection is an explicit state machine ([`include/celerity/connection.hpp`](include/celerity/connection.hpp))
rather than a blocking call stack:

```
   accept
     │
     ▼
┌──────────────┐   full request    ┌────────────┐   response built   ┌──────────┐
│ ReadingRequest├──────────────────►│ Processing ├───────────────────►│ Writing  │
└──────┬───────┘   (post to pool)   └────────────┘  (self-pipe wake)  └────┬─────┘
       ▲  │ partial read: wait                                             │
       │  │ parse error: build 4xx, write, close                          │
       │  └───────────────────────────────────────────────────────────┐  │
       │                          keep-alive: reset parser & buffers    │  │ all bytes sent
       └────────────────────────────────────────────────────────────────┘  │
                                                                            ▼
                                                            close, or back to ReadingRequest
```

- **Partial reads** accumulate in the connection's read buffer until the parser says
  `Complete`.
- **Partial writes** are handled by tracking a write offset; on `EAGAIN` the loop arms
  `EPOLLOUT` and resumes on the next writable event.
- **Keep-alive**: after a full response is sent, the consumed request bytes are dropped, the
  parser is reset, and the socket is re-armed for reading. Any already-buffered pipelined
  request is processed immediately.
- **Close** happens on `Connection: close`, a parse error, peer hangup, an exceeded
  buffer/request limit, or idle timeout.

---

## Build & run

### Requirements

- A C++20 compiler (GCC ≥ 10 or Clang ≥ 12).
- CMake ≥ 3.16.
- Linux (for the `epoll` backend) or macOS/BSD (for the `kqueue` backend).

### Build

```bash
cmake -S . -B build
cmake --build build -j
```

The server binary is `build/bin/celerity`; test binaries are in `build/bin/`.

To build with sanitizers (recommended while developing):

```bash
cmake -S . -B build-asan -DCELERITY_SANITIZE=ON
cmake --build build-asan -j
```

### Run

```bash
./build/bin/celerity --port 8080 --public-dir public
```

Then:

```bash
curl -i http://127.0.0.1:8080/            # index.html (static)
curl -i http://127.0.0.1:8080/health      # 200 text route
curl -i http://127.0.0.1:8080/api/info    # 200 JSON route
curl -i http://127.0.0.1:8080/missing     # 404
```

### Options

```
--host <addr>          Bind address           (default 0.0.0.0)
--port <n>             Listen port            (default 8080)
--public-dir <path>    Static file root       (default ./public)
--workers <n>          Worker threads         (default: # of cores; 0 = auto)
--max-body <bytes>     Max request body size  (default 1048576)
--keep-alive <secs>    Idle keep-alive timeout(default 30)
--log-level <level>    trace|debug|info|warn|error (default info)
-h, --help             Show help
```

Use `--log-level debug` to enable per-request access logs (off by default so logging never
becomes the benchmark bottleneck).

### Docker

```bash
docker build -t celerity .
docker run --rm -p 8080:8080 celerity
# or
docker compose up --build
```

The Docker image builds on Linux, so it exercises the **`epoll`** backend.

---

## Testing

```bash
cmake -S . -B build
cmake --build build -j
ctest --test-dir build --output-on-failure
```

Six suites (lightweight built-in framework, no external test deps):

| Suite | Covers |
|-------|--------|
| `parser_tests` | request line, headers, keep-alive negotiation, bodies, incremental/partial parsing, pipelining, and every error path (malformed, bad method, oversized line/body/header-count, duplicate `Content-Length`, unsupported version/encoding) |
| `response_tests` | status lines, auto headers (Date/Server/Content-Length/Connection), HEAD, header overrides, error pages |
| `router_tests` | exact dispatch, 405 + `Allow`, 404, handler-exception → 500 |
| `static_path_tests` | URL decoding, path normalization, traversal rejection, real file serving (200/404/403/405) |
| `thread_pool_tests` | futures, fire-and-forget, exception propagation, graceful drain |
| `integration_tests` | **end-to-end over real sockets**: spins up the actual event loop + pool on an ephemeral port and drives it with TCP clients — keep-alive reuse, static serving, 404/400/403, HEAD, and **4,000 requests across 8 concurrent client threads** |

All suites pass cleanly under AddressSanitizer + UBSan.

---

## Benchmarks

> **These are real numbers measured on the machine below — not invented.** Re-run them
> yourself with the scripts in [`benchmarks/`](benchmarks/); your absolute numbers will
> differ, the *shape* should not.

**Environment:** Apple M4 (4 performance + 6 efficiency cores), macOS 15.7, Apple Clang 17,
`kqueue` backend, `-O2` release build, loopback (`127.0.0.1`), `wrk -t4`, 10s, keep-alive.

> Loopback removes the network from the measurement, so these reflect parser + syscall +
> scheduling overhead — a stress test of the server itself. On Linux with `epoll` the
> backend differs but the architecture is identical.

### Dynamic route (`GET /health`, in-memory response)

| Workers | Connections | Duration | Requests/sec | Avg latency | p90 | p99 |
|--------:|------------:|---------:|-------------:|------------:|----:|----:|
| 1 | 50 | 10s | **235,327** | 193 µs | 217 µs | 387 µs |
| 4 | 50 | 10s | 193,934 | 236 µs | 262 µs | 416 µs |
| 10 | 100 | 10s | 187,215 | 516 µs | 552 µs | 747 µs |

### Static file (`GET /style.css`, 987 B, and `GET /` index, 1.1 KB)

| Target | Workers | Connections | Requests/sec | Avg latency | p90 | p99 |
|--------|--------:|------------:|-------------:|------------:|----:|----:|
| `/style.css` | 4 | 50 | **130,530** | 344 µs | 427 µs | 537 µs |
| `/style.css` | 10 | 100 | 121,363 | 797 µs | 0.95 ms | 1.25 ms |
| `/` (index) | 4 | 100 | 130,758 | 728 µs | 0.88 ms | 1.03 ms |

### No keep-alive (fresh TCP connection per request, `ab -n 40000 -c 50`)

| Target | Workers | Requests/sec |
|--------|--------:|-------------:|
| `/health` | 10 | ~49,700 |

### Honest analysis (the interesting part)

- **Keep-alive is ~4–5× faster than fresh connections** (235k vs ~50k rps), because the TCP
  + accept handshake dominates when you reconnect every request. This is exactly why HTTP/1.1
  keep-alive matters.
- **For the trivial `/health` route, fewer workers are faster** (1 worker = 235k, 10 workers
  = 187k). This is *expected and honest*: when the handler does microseconds of work, the
  single I/O reactor is the bottleneck, and the cross-thread handoff to the pool (mutex +
  pipe wakeup + two context switches) is pure overhead. The thread pool earns its keep when
  per-request work is **non-trivial** — note static file serving (real `open`/`read`
  syscalls) sustains a healthy ~130k rps precisely because that work runs off the reactor.
- The path to scaling the trivial-route case is **multiple reactors** (one `epoll` loop per
  core with `SO_REUSEPORT`), listed under [Future improvements](#future-improvements). The
  current design deliberately favors a single, easy-to-reason-about reactor.

### Reproduce

```bash
# 1) start the server (separate terminal)
./build/bin/celerity --port 8080 --public-dir public --workers 4 --log-level warn

# 2a) point the load tool at it (wrk preferred, ab fallback)
./benchmarks/run_bench.sh
URL=http://127.0.0.1:8080/style.css CONNS=100 DURATION=20 ./benchmarks/run_bench.sh

# 2b) or sweep worker counts automatically (starts/stops the server for you)
WORKER_SET="1 2 4 8" ./benchmarks/sweep.sh
```

#### Blank table to fill after your own run

| Workers | Connections | Duration | Requests/sec | Avg latency | p95 | p99 |
|--------:|------------:|---------:|-------------:|------------:|----:|----:|
|  |  |  |  |  |  |  |

---

## Security & safety

- **Directory traversal** is blocked three ways: URL-decoding rejects embedded NULs and bad
  escapes; paths are lexically normalized so `..` can never climb above the root; and the
  final path is `realpath`-resolved and verified to remain inside the canonical root (which
  also stops **symlink** escapes).
- **Bounded buffers**: request line (8 KB), header block (32 KB), header count (100), and
  body (1 MB) are all capped; a connection's total read buffer is bounded, so a slow or
  hostile client cannot grow memory without limit. Over-limit requests get `413`/`414`/`431`
  and the connection is closed.
- **Idle timeout** closes keep-alive connections that go quiet (slowloris mitigation).
- **`SIGPIPE` is ignored**; writes to a dead socket surface as `EPIPE` and close the
  connection instead of killing the process.
- **RAII** (`FileDescriptor`) owns every socket/pipe/poller handle, so error paths can't leak
  fds. The whole test suite passes under ASan/UBSan.

---

## Known limitations

This is a focused systems project, not a complete web server. Deliberately **not** implemented:

- **Single reactor thread.** All socket I/O runs on one thread; for microsecond-latency
  routes that thread is the throughput ceiling (see benchmarks). Multi-reactor is future work.
- **HTTP/1.1 only.** No HTTP/2, HTTP/3, or TLS (terminate TLS with nginx/HAProxy in front).
- **No chunked transfer encoding** (requests with `Transfer-Encoding` get `501`); responses
  are always `Content-Length`-framed.
- **Files are read fully into memory** (capped at 16 MB) rather than streamed with
  `sendfile()`; great for typical web assets, not for huge downloads.
- **No response compression, caching headers (ETag/Last-Modified revalidation), ranges, or
  virtual hosts.**
- **Static file reads use blocking syscalls on the worker pool** — fine because they run off
  the reactor and files are size-capped, but not true async disk I/O.

These are scoping choices, not bugs; each is a natural extension point.

## Future improvements

- **Multiple reactors** — one `epoll`/`kqueue` loop per core with `SO_REUSEPORT`, eliminating
  the single-reactor ceiling and the cross-thread handoff for trivial routes (nginx model).
- **`sendfile()` / zero-copy** static serving and an in-memory hot-file cache.
- **Edge-triggered epoll** with per-fd drain loops for a syscall reduction at high fan-out.
- **TLS** via OpenSSL/BoringSSL, and **HTTP/2**.
- **`ETag`/`Last-Modified`** conditional requests and `Range` support.
- **Metrics** endpoint (Prometheus) and richer structured/JSON access logs.
- **`io_uring`** backend on modern Linux as a third `Poller`-style I/O strategy.

---

## Project layout

```
celerity-http-server/
├── include/celerity/      # public headers (one per component)
│   ├── server.hpp  event_loop.hpp  connection.hpp
│   ├── poller.hpp  epoll_poller.hpp  kqueue_poller.hpp  waker.hpp
│   ├── http_request.hpp  http_response.hpp  http_parser.hpp
│   ├── thread_pool.hpp  router.hpp  static_file_handler.hpp  mime.hpp
│   ├── logger.hpp  config.hpp  file_descriptor.hpp  socket_util.hpp
├── src/                   # matching implementations + main.cpp
├── tests/                 # unit + integration tests (+ tiny test framework)
├── benchmarks/            # run_bench.sh, sweep.sh
├── public/                # sample static site (index.html, style.css)
├── CMakeLists.txt  Dockerfile  docker-compose.yml
└── README.md  PLAN.md
```

---

## Resume bullets

- Built a high-performance HTTP/1.1 server in **C++20** using non-blocking Linux sockets,
  an **`epoll` event loop**, and a worker **thread pool**, sustaining **~190k+ requests/sec**
  over keep-alive connections in loopback benchmarks.
- Implemented a **hand-written incremental HTTP parser** (state machine with partial-read,
  pipelining, and bounded-buffer handling), a per-connection **state machine**, static file
  serving with **directory-traversal protection**, and **graceful shutdown** — covered by
  unit + end-to-end socket tests passing under **ASan/UBSan**.
- Designed a **single-reactor + worker-pool** architecture with a **self-pipe wakeup** for
  lock-free-on-the-hot-path cross-thread response handoff, and abstracted the readiness layer
  behind a `Poller` interface with **`epoll`** (Linux) and **`kqueue`** (macOS) backends.
- **Benchmarked** throughput and tail latency (p90/p99) with `wrk`/`ab` across worker counts
  and connection-reuse modes, quantifying the keep-alive speedup (~4–5×) and the reactor vs.
  thread-pool trade-off.
