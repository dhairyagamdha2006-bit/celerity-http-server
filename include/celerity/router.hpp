#pragma once

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "celerity/http_request.hpp"
#include "celerity/http_response.hpp"
#include "celerity/static_file_handler.hpp"

namespace celerity {

using RouteHandler = std::function<HttpResponse(const HttpRequest&)>;

// Routes a request to a registered handler or to the static file handler.
//
// Dispatch rules:
//   * exact (method, path) match  -> that handler
//   * path is registered for some other method -> 405 Method Not Allowed
//     (with an Allow header listing the methods that are registered)
//   * otherwise, if a static handler is set and the method is GET/HEAD -> static
//   * else -> 404 Not Found
class Router {
public:
    // Register a handler for an exact method+path pair.
    void add_route(HttpMethod method, std::string path, RouteHandler handler);

    // Set the fallback static file handler (may be null to disable static serving).
    void set_static_handler(std::shared_ptr<StaticFileHandler> handler) {
        static_handler_ = std::move(handler);
    }

    // Dispatch a parsed request to a response. Never throws; handler exceptions
    // are converted to 500 Internal Server Error.
    HttpResponse route(const HttpRequest& request) const;

private:
    // path -> (method -> handler)
    std::map<std::string, std::map<HttpMethod, RouteHandler>> routes_;
    std::shared_ptr<StaticFileHandler> static_handler_;

    std::vector<HttpMethod> methods_for(const std::string& path) const;
};

}  // namespace celerity
