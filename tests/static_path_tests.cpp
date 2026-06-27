#include "celerity/static_file_handler.hpp"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

#include "test_framework.hpp"

using namespace celerity;

// --- pure path-logic tests (no filesystem) ---

TEST("url_decode handles percent-encoding") {
    std::string out;
    REQUIRE(url_decode("/a%20b/c%2Fd", out));
    REQUIRE_EQ(out, std::string("/a b/c/d"));
}

TEST("url_decode rejects malformed and NUL escapes") {
    std::string out;
    REQUIRE(!url_decode("/bad%", out));
    REQUIRE(!url_decode("/bad%zz", out));
    REQUIRE(!url_decode("/nul%00byte", out));
}

TEST("normalize_path resolves . and .. within bounds") {
    std::string out;
    REQUIRE(normalize_path("/a/./b/../c", out));
    REQUIRE_EQ(out, std::string("/a/c"));
    REQUIRE(normalize_path("/a//b///c", out));
    REQUIRE_EQ(out, std::string("/a/b/c"));
}

TEST("normalize_path rejects traversal above root") {
    std::string out;
    REQUIRE(!normalize_path("/../etc/passwd", out));
    REQUIRE(!normalize_path("/a/../../escape", out));
}

TEST("normalize_path preserves trailing slash (directory request)") {
    std::string out;
    REQUIRE(normalize_path("/dir/", out));
    REQUIRE_EQ(out, std::string("/dir/"));
}

// --- filesystem-backed serve() tests ---

namespace {
std::string make_temp_dir() {
    char tmpl[] = "/tmp/celerity_test_XXXXXX";
    char* dir = ::mkdtemp(tmpl);
    REQUIRE(dir != nullptr);
    return std::string(dir);
}

void write_file(const std::string& path, const std::string& content) {
    std::ofstream f(path, std::ios::binary);
    f << content;
}
}  // namespace

TEST("serve returns 200 with file contents for an existing file") {
    std::string dir = make_temp_dir();
    write_file(dir + "/hello.txt", "hello celerity");
    StaticFileHandler handler(dir, 1 << 20);

    HttpRequest req;
    req.method = HttpMethod::Get;
    req.path = "/hello.txt";
    auto resp = handler.serve(req);
    REQUIRE_EQ(resp.status(), 200);
    REQUIRE_EQ(resp.body(), std::string("hello celerity"));
}

TEST("serve returns index.html for a directory request") {
    std::string dir = make_temp_dir();
    write_file(dir + "/index.html", "<h1>home</h1>");
    StaticFileHandler handler(dir, 1 << 20);

    HttpRequest req;
    req.method = HttpMethod::Get;
    req.path = "/";
    auto resp = handler.serve(req);
    REQUIRE_EQ(resp.status(), 200);
    REQUIRE_EQ(resp.body(), std::string("<h1>home</h1>"));
}

TEST("serve returns 404 for a missing file") {
    std::string dir = make_temp_dir();
    StaticFileHandler handler(dir, 1 << 20);
    HttpRequest req;
    req.method = HttpMethod::Get;
    req.path = "/does-not-exist";
    REQUIRE_EQ(handler.serve(req).status(), 404);
}

TEST("serve blocks directory traversal with 403") {
    std::string dir = make_temp_dir();
    StaticFileHandler handler(dir, 1 << 20);
    HttpRequest req;
    req.method = HttpMethod::Get;
    req.path = "/../../../../etc/passwd";
    REQUIRE_EQ(handler.serve(req).status(), 403);
}

TEST("serve rejects non-GET/HEAD with 405") {
    std::string dir = make_temp_dir();
    StaticFileHandler handler(dir, 1 << 20);
    HttpRequest req;
    req.method = HttpMethod::Post;
    req.path = "/whatever";
    REQUIRE_EQ(handler.serve(req).status(), 405);
}

TEST("resolve_path returns empty for traversal, a rooted path otherwise") {
    std::string dir = make_temp_dir();
    StaticFileHandler handler(dir, 1 << 20);
    REQUIRE_EQ(handler.resolve_path("/../escape"), std::string());
    // A normal path stays under the (canonicalized) root.
    std::string resolved = handler.resolve_path("/a/b.txt");
    REQUIRE(resolved.find("/a/b.txt") != std::string::npos);
}

CELERITY_TEST_MAIN()
