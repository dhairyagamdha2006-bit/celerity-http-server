#include "celerity/http_parser.hpp"

#include <string>

#include "test_framework.hpp"

using namespace celerity;

namespace {
ParseStatus feed(HttpParser& p, const std::string& data) { return p.parse(data); }
}  // namespace

TEST("valid GET request parses method, path and version") {
    HttpParser p;
    auto status = feed(p, "GET /index.html HTTP/1.1\r\nHost: localhost\r\n\r\n");
    REQUIRE(status == ParseStatus::Complete);
    const auto& req = p.request();
    REQUIRE(req.method == HttpMethod::Get);
    REQUIRE_EQ(req.path, std::string("/index.html"));
    REQUIRE_EQ(req.http_major, 1);
    REQUIRE_EQ(req.http_minor, 1);
}

TEST("query string is split from the path") {
    HttpParser p;
    feed(p, "GET /search?q=cats&page=2 HTTP/1.1\r\nHost: x\r\n\r\n");
    REQUIRE_EQ(p.request().path, std::string("/search"));
    REQUIRE_EQ(p.request().query, std::string("q=cats&page=2"));
}

TEST("headers are captured and looked up case-insensitively") {
    HttpParser p;
    feed(p,
         "GET / HTTP/1.1\r\n"
         "Host: example.com\r\n"
         "Content-Type: text/plain\r\n"
         "X-Custom:    spaced value   \r\n\r\n");
    const auto& req = p.request();
    REQUIRE_EQ(req.headers.size(), static_cast<std::size_t>(3));
    REQUIRE(req.header("host").has_value());
    REQUIRE_EQ(std::string(*req.header("HOST")), std::string("example.com"));
    // OWS around the value is trimmed.
    REQUIRE_EQ(std::string(*req.header("X-Custom")), std::string("spaced value"));
}

TEST("HTTP/1.1 defaults to keep-alive") {
    HttpParser p;
    feed(p, "GET / HTTP/1.1\r\nHost: x\r\n\r\n");
    REQUIRE(p.request().keep_alive == true);
}

TEST("Connection: close disables keep-alive") {
    HttpParser p;
    feed(p, "GET / HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n");
    REQUIRE(p.request().keep_alive == false);
}

TEST("HTTP/1.0 defaults to close but honors keep-alive") {
    HttpParser p1;
    feed(p1, "GET / HTTP/1.0\r\nHost: x\r\n\r\n");
    REQUIRE(p1.request().keep_alive == false);

    HttpParser p2;
    feed(p2, "GET / HTTP/1.0\r\nHost: x\r\nConnection: keep-alive\r\n\r\n");
    REQUIRE(p2.request().keep_alive == true);
}

TEST("body is read according to Content-Length") {
    HttpParser p;
    auto status = feed(p,
                       "POST /submit HTTP/1.1\r\nHost: x\r\n"
                       "Content-Length: 11\r\n\r\nhello world");
    REQUIRE(status == ParseStatus::Complete);
    REQUIRE_EQ(p.request().body, std::string("hello world"));
}

TEST("partial request returns NeedMore until complete (incremental parse)") {
    HttpParser p;
    std::string buf = "GET /partial HT";
    REQUIRE(p.parse(buf) == ParseStatus::NeedMore);
    buf += "TP/1.1\r\nHost: x\r\n";
    REQUIRE(p.parse(buf) == ParseStatus::NeedMore);
    buf += "\r\n";
    REQUIRE(p.parse(buf) == ParseStatus::Complete);
    REQUIRE_EQ(p.request().path, std::string("/partial"));
}

TEST("body that arrives in two chunks completes") {
    HttpParser p;
    std::string buf = "POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nab";
    REQUIRE(p.parse(buf) == ParseStatus::NeedMore);
    buf += "cde";
    REQUIRE(p.parse(buf) == ParseStatus::Complete);
    REQUIRE_EQ(p.request().body, std::string("abcde"));
}

TEST("unknown but well-formed method is accepted as Unknown") {
    HttpParser p;
    auto status = feed(p, "BREW /coffee HTTP/1.1\r\nHost: x\r\n\r\n");
    REQUIRE(status == ParseStatus::Complete);
    REQUIRE(p.request().method == HttpMethod::Unknown);
    REQUIRE_EQ(p.request().method_text, std::string("BREW"));
}

TEST("malformed request line is rejected with 400") {
    HttpParser p;
    auto status = feed(p, "GET_only_one_token\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 400);
}

TEST("invalid method token characters are rejected with 400") {
    HttpParser p;
    auto status = feed(p, "G/ET / HTTP/1.1\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 400);
}

TEST("non-origin-form target is rejected") {
    HttpParser p;
    auto status = feed(p, "GET http://evil/ HTTP/1.1\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 400);
}

TEST("unsupported HTTP major version is rejected with 505") {
    HttpParser p;
    auto status = feed(p, "GET / HTTP/2.0\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 505);
}

TEST("transfer-encoding is rejected with 501 (not implemented)") {
    HttpParser p;
    auto status = feed(p, "POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 501);
}

TEST("oversized request line is rejected with 414") {
    ParserLimits limits;
    limits.max_request_line_bytes = 32;
    HttpParser p(limits);
    std::string longpath(100, 'a');
    auto status = feed(p, "GET /" + longpath + " HTTP/1.1\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 414);
}

TEST("too-large Content-Length is rejected with 413") {
    ParserLimits limits;
    limits.max_body_bytes = 16;
    HttpParser p(limits);
    auto status = feed(p, "POST / HTTP/1.1\r\nContent-Length: 1000\r\n\r\n");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 413);
}

TEST("too many headers is rejected with 431") {
    ParserLimits limits;
    limits.max_header_count = 3;
    HttpParser p(limits);
    std::string req = "GET / HTTP/1.1\r\n";
    for (int i = 0; i < 10; ++i) req += "X-H" + std::to_string(i) + ": v\r\n";
    req += "\r\n";
    auto status = feed(p, req);
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 431);
}

TEST("duplicate Content-Length is rejected") {
    HttpParser p;
    auto status = feed(p,
                       "POST / HTTP/1.1\r\nContent-Length: 1\r\n"
                       "Content-Length: 2\r\n\r\nx");
    REQUIRE(status == ParseStatus::Error);
    REQUIRE_EQ(p.error_status(), 400);
}

TEST("consumed() reports request size, leaving pipelined bytes") {
    HttpParser p;
    std::string two = "GET /a HTTP/1.1\r\nHost: x\r\n\r\nGET /b HTTP/1.1\r\n\r\n";
    REQUIRE(p.parse(two) == ParseStatus::Complete);
    REQUIRE_EQ(p.request().path, std::string("/a"));
    std::string leftover = two.substr(p.consumed());
    REQUIRE_EQ(leftover, std::string("GET /b HTTP/1.1\r\n\r\n"));

    // The same parser, after reset(), parses the next pipelined request.
    p.reset();
    REQUIRE(p.parse(leftover) == ParseStatus::Complete);
    REQUIRE_EQ(p.request().path, std::string("/b"));
}

CELERITY_TEST_MAIN()
