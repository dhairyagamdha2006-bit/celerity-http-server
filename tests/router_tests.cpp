#include "celerity/router.hpp"

#include <string>

#include "test_framework.hpp"

using namespace celerity;

namespace {
HttpRequest make_request(HttpMethod method, std::string path) {
    HttpRequest req;
    req.method = method;
    req.method_text = to_string(method);
    req.path = std::move(path);
    req.keep_alive = true;
    return req;
}
}  // namespace

TEST("exact method+path route is dispatched") {
    Router router;
    router.add_route(HttpMethod::Get, "/health", [](const HttpRequest&) {
        return HttpResponse::make_text(200, "ok");
    });
    auto resp = router.route(make_request(HttpMethod::Get, "/health"));
    REQUIRE_EQ(resp.status(), 200);
    REQUIRE_EQ(resp.body(), std::string("ok"));
}

TEST("known path, wrong method -> 405 with Allow header") {
    Router router;
    router.add_route(HttpMethod::Get, "/only-get", [](const HttpRequest&) {
        return HttpResponse(200);
    });
    auto resp = router.route(make_request(HttpMethod::Post, "/only-get"));
    REQUIRE_EQ(resp.status(), 405);
    std::string out = resp.serialize();
    REQUIRE(out.find("Allow: ") != std::string::npos);
    REQUIRE(out.find("GET") != std::string::npos);
}

TEST("unknown path with no static handler -> 404") {
    Router router;
    auto resp = router.route(make_request(HttpMethod::Get, "/nope"));
    REQUIRE_EQ(resp.status(), 404);
}

TEST("handler exceptions are converted to 500") {
    Router router;
    router.add_route(HttpMethod::Get, "/boom", [](const HttpRequest&) -> HttpResponse {
        throw std::runtime_error("kaboom");
    });
    auto resp = router.route(make_request(HttpMethod::Get, "/boom"));
    REQUIRE_EQ(resp.status(), 500);
}

TEST("keep-alive intent flows from request into the error response") {
    Router router;
    HttpRequest req = make_request(HttpMethod::Get, "/missing");
    req.keep_alive = true;
    auto resp = router.route(req);
    REQUIRE_EQ(resp.status(), 404);
    REQUIRE(resp.keep_alive() == true);
}

CELERITY_TEST_MAIN()
