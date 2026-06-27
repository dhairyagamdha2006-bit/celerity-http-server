// End-to-end tests: spin up a real EventLoop (epoll on Linux, kqueue on macOS)
// with a worker ThreadPool on an ephemeral port, then drive it with real TCP
// client sockets. This exercises accept, non-blocking read/write, the parser,
// the worker handoff, keep-alive, and graceful shutdown together.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "celerity/config.hpp"
#include "celerity/event_loop.hpp"
#include "celerity/router.hpp"
#include "celerity/static_file_handler.hpp"
#include "celerity/thread_pool.hpp"
#include "test_framework.hpp"

using namespace celerity;

namespace {

std::string make_temp_dir() {
    char tmpl[] = "/tmp/celerity_itest_XXXXXX";
    char* dir = ::mkdtemp(tmpl);
    REQUIRE(dir != nullptr);
    return std::string(dir);
}

void write_file(const std::string& path, const std::string& content) {
    std::ofstream f(path, std::ios::binary);
    f << content;
}

int connect_to(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    REQUIRE(fd >= 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    timeval tv{3, 0};  // fail (rather than hang) if the server misbehaves
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    REQUIRE(::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    return fd;
}

bool send_all(int fd, const std::string& data) {
    std::size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::send(fd, data.data() + off, data.size() - off, 0);
        if (n <= 0) return false;
        off += static_cast<std::size_t>(n);
    }
    return true;
}

std::size_t parse_content_length(const std::string& headers) {
    std::string lower = headers;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    auto pos = lower.find("content-length:");
    if (pos == std::string::npos) return 0;
    pos += std::string("content-length:").size();
    while (pos < lower.size() && lower[pos] == ' ') ++pos;
    std::size_t value = 0;
    while (pos < lower.size() && std::isdigit(static_cast<unsigned char>(lower[pos]))) {
        value = value * 10 + static_cast<std::size_t>(lower[pos] - '0');
        ++pos;
    }
    return value;
}

// Read exactly one HTTP response (headers + Content-Length body).
std::string read_one_response(int fd) {
    std::string buf;
    std::size_t header_end = std::string::npos;
    while (header_end == std::string::npos) {
        char tmp[4096];
        ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n <= 0) return buf;
        buf.append(tmp, static_cast<std::size_t>(n));
        header_end = buf.find("\r\n\r\n");
    }
    std::size_t body_start = header_end + 4;
    std::size_t want = parse_content_length(buf.substr(0, header_end));
    while (buf.size() - body_start < want) {
        char tmp[4096];
        ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
        if (n <= 0) break;
        buf.append(tmp, static_cast<std::size_t>(n));
    }
    return buf;
}

// Owns a running server on an ephemeral port for the duration of one test.
struct Fixture {
    Config cfg;
    std::unique_ptr<ThreadPool> pool;
    Router router;
    std::shared_ptr<StaticFileHandler> static_handler;
    std::unique_ptr<EventLoop> loop;
    std::thread thread;
    uint16_t port = 0;
    std::string docroot;

    Fixture() {
        docroot = make_temp_dir();
        write_file(docroot + "/file.txt", "static-body");

        cfg.host = "127.0.0.1";
        cfg.port = 0;  // ephemeral
        cfg.worker_threads = 4;

        pool = std::make_unique<ThreadPool>(4);
        static_handler = std::make_shared<StaticFileHandler>(docroot, 1 << 20);
        router.set_static_handler(static_handler);
        router.add_route(HttpMethod::Get, "/health", [](const HttpRequest& r) {
            return HttpResponse::make_text(200, "ok\n", r.keep_alive);
        });

        loop = std::make_unique<EventLoop>(cfg, router, *pool);
        REQUIRE(loop->bind_and_listen());
        port = loop->bound_port();
        REQUIRE(port != 0);
        thread = std::thread([this] { loop->run(); });
    }

    ~Fixture() {
        loop->notify_stop();
        if (thread.joinable()) thread.join();
        pool->stop();
    }
};

bool status_is(const std::string& resp, const std::string& code_phrase) {
    return resp.rfind("HTTP/1.1 " + code_phrase, 0) == 0;
}

}  // namespace

TEST("GET /health returns 200 ok") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "GET /health HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "200 OK"));
    REQUIRE(resp.find("\r\n\r\nok\n") != std::string::npos);
    ::close(fd);
}

TEST("two requests reuse one keep-alive connection") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "GET /health HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string r1 = read_one_response(fd);
    REQUIRE(status_is(r1, "200 OK"));
    REQUIRE(r1.find("Connection: keep-alive") != std::string::npos);

    // Same socket, second request.
    REQUIRE(send_all(fd, "GET /health HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string r2 = read_one_response(fd);
    REQUIRE(status_is(r2, "200 OK"));
    ::close(fd);
}

TEST("static file is served from the public directory") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "GET /file.txt HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "200 OK"));
    REQUIRE(resp.find("\r\n\r\nstatic-body") != std::string::npos);
    ::close(fd);
}

TEST("unknown path returns 404") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "GET /nope HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "404 Not Found"));
    ::close(fd);
}

TEST("malformed request returns 400 and closes") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "NONSENSE\r\n\r\n"));
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "400 Bad Request"));
    ::close(fd);
}

TEST("HEAD returns headers without a body") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "HEAD /file.txt HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "200 OK"));
    REQUIRE(resp.find("Content-Length: 11") != std::string::npos);
    // Body must be absent: response ends right after the header terminator.
    REQUIRE(resp.find("\r\n\r\n") + 4 == resp.size());
    ::close(fd);
}

TEST("traversal attempt over the wire returns 403") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "GET /../../etc/passwd HTTP/1.1\r\nHost: x\r\n\r\n"));
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "403 Forbidden"));
    ::close(fd);
}

TEST("request followed by half-close (SHUT_WR) still gets a response") {
    Fixture fx;
    int fd = connect_to(fx.port);
    REQUIRE(send_all(fd, "GET /health HTTP/1.1\r\nHost: x\r\n\r\n"));
    ::shutdown(fd, SHUT_WR);  // client is done sending but still wants the reply
    std::string resp = read_one_response(fd);
    REQUIRE(status_is(resp, "200 OK"));
    REQUIRE(resp.find("Connection: close") != std::string::npos);
    ::close(fd);
}

TEST("server handles many concurrent clients correctly") {
    Fixture fx;
    constexpr int kThreads = 8;
    constexpr int kPerThread = 100;
    std::vector<std::thread> clients;
    std::atomic<int> ok{0};
    for (int t = 0; t < kThreads; ++t) {
        clients.emplace_back([&fx, &ok] {
            for (int i = 0; i < kPerThread; ++i) {
                int fd = connect_to(fx.port);
                // Each connection serves several keep-alive requests.
                bool good = true;
                for (int j = 0; j < 5; ++j) {
                    if (!send_all(fd, "GET /health HTTP/1.1\r\nHost: x\r\n\r\n")) {
                        good = false;
                        break;
                    }
                    std::string resp = read_one_response(fd);
                    if (resp.rfind("HTTP/1.1 200 OK", 0) != 0) {
                        good = false;
                        break;
                    }
                }
                if (good) ok.fetch_add(1, std::memory_order_relaxed);
                ::close(fd);
            }
        });
    }
    for (auto& c : clients) c.join();
    REQUIRE_EQ(ok.load(), kThreads * kPerThread);
}

int main() {
    ::signal(SIGPIPE, SIG_IGN);  // writing to a closed socket must not kill us
    return ::celerity::test::run_all();
}
