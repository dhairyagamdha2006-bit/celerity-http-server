#include <iostream>
#include <string>

#include "celerity/config.hpp"
#include "celerity/http_response.hpp"
#include "celerity/logger.hpp"
#include "celerity/server.hpp"

using namespace celerity;

int main(int argc, char** argv) {
    Config config;
    bool show_help = false;
    if (!Config::from_args(argc, argv, config, show_help)) {
        Config::print_usage(argv[0]);
        return 2;
    }
    if (show_help) {
        Config::print_usage(argv[0]);
        return 0;
    }
    if (!Logger::instance().set_level(config.log_level)) {
        std::cerr << "warning: unknown log level '" << config.log_level
                  << "', using info\n";
        Logger::instance().set_level(LogLevel::Info);
    }

    Server server(config);

    // A couple of example dynamic routes alongside static file serving, to show
    // the router in action. Everything else falls through to ./public.
    server.router().add_route(HttpMethod::Get, "/health", [](const HttpRequest& req) {
        return HttpResponse::make_text(200, "ok\n", req.keep_alive);
    });
    server.router().add_route(HttpMethod::Get, "/api/info", [](const HttpRequest& req) {
        HttpResponse r(200);
        r.keep_alive(req.keep_alive);
        r.set_content_type("application/json; charset=utf-8");
        r.set_body(
            "{\"server\":\"celerity\",\"version\":\"1.0\","
            "\"message\":\"high-performance HTTP/1.1 server\"}\n");
        return r;
    });

    return server.run();
}
