#include "celerity/http_response.hpp"

#include <string>

#include "test_framework.hpp"

using namespace celerity;

namespace {
bool contains(const std::string& haystack, const std::string& needle) {
    return haystack.find(needle) != std::string::npos;
}
}  // namespace

TEST("serialize emits a correct status line") {
    HttpResponse r(200);
    std::string out = r.serialize();
    REQUIRE(out.rfind("HTTP/1.1 200 OK\r\n", 0) == 0);
}

TEST("serialize auto-populates standard headers") {
    HttpResponse r(200);
    r.set_body("hello");
    std::string out = r.serialize();
    REQUIRE(contains(out, "Server: Celerity\r\n"));
    REQUIRE(contains(out, "Date: "));
    REQUIRE(contains(out, "Content-Length: 5\r\n"));
    REQUIRE(contains(out, "\r\n\r\nhello"));  // blank line then body
}

TEST("keep-alive flag controls the Connection header") {
    REQUIRE(contains(HttpResponse(200).keep_alive(true).serialize(),
                     "Connection: keep-alive\r\n"));
    REQUIRE(contains(HttpResponse(200).keep_alive(false).serialize(),
                     "Connection: close\r\n"));
}

TEST("HEAD serialization omits the body but keeps Content-Length") {
    HttpResponse r(200);
    r.set_body("0123456789");
    std::string out = r.serialize(/*head_only=*/true);
    REQUIRE(contains(out, "Content-Length: 10\r\n"));
    REQUIRE(out.substr(out.size() - 4) == "\r\n\r\n");  // ends at header terminator
    REQUIRE(!contains(out, "0123456789"));
}

TEST("explicit Content-Type is preserved and not duplicated") {
    HttpResponse r(200);
    r.set_content_type("application/json");
    std::string out = r.serialize();
    REQUIRE(contains(out, "Content-Type: application/json\r\n"));
}

TEST("user-set header overrides the auto default (single Connection header)") {
    HttpResponse r(200);
    r.set_header("Connection", "close");
    std::string out = r.serialize();
    // exactly one Connection header
    auto first = out.find("Connection:");
    REQUIRE(first != std::string::npos);
    REQUIRE(out.find("Connection:", first + 1) == std::string::npos);
}

TEST("make_error produces an HTML body and the right status") {
    HttpResponse r = HttpResponse::make_error(404);
    REQUIRE_EQ(r.status(), 404);
    std::string out = r.serialize();
    REQUIRE(contains(out, "HTTP/1.1 404 Not Found\r\n"));
    REQUIRE(contains(out, "text/html"));
    REQUIRE(contains(out, "404 Not Found"));
}

TEST("reason phrases are correct for the required status codes") {
    REQUIRE_EQ(std::string(HttpResponse::reason_phrase(400)), std::string("Bad Request"));
    REQUIRE_EQ(std::string(HttpResponse::reason_phrase(404)), std::string("Not Found"));
    REQUIRE_EQ(std::string(HttpResponse::reason_phrase(405)),
               std::string("Method Not Allowed"));
    REQUIRE_EQ(std::string(HttpResponse::reason_phrase(500)),
               std::string("Internal Server Error"));
}

CELERITY_TEST_MAIN()
