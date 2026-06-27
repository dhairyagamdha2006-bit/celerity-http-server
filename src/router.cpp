#include "celerity/router.hpp"

#include "celerity/logger.hpp"

namespace celerity {

void Router::add_route(HttpMethod method, std::string path, RouteHandler handler) {
    routes_[std::move(path)][method] = std::move(handler);
}

std::vector<HttpMethod> Router::methods_for(const std::string& path) const {
    std::vector<HttpMethod> methods;
    auto it = routes_.find(path);
    if (it != routes_.end()) {
        for (const auto& [method, handler] : it->second) {
            methods.push_back(method);
        }
    }
    return methods;
}

HttpResponse Router::route(const HttpRequest& request) const {
    // 1. Exact (method, path) route wins.
    auto path_it = routes_.find(request.path);
    if (path_it != routes_.end()) {
        auto method_it = path_it->second.find(request.method);
        if (method_it != path_it->second.end()) {
            try {
                return method_it->second(request);
            } catch (const std::exception& e) {
                CELERITY_LOG(Error) << "handler threw: " << e.what()
                                    << " path=" << request.path;
                return HttpResponse::make_error(500, request.keep_alive);
            } catch (...) {
                CELERITY_LOG(Error) << "handler threw unknown exception path="
                                    << request.path;
                return HttpResponse::make_error(500, request.keep_alive);
            }
        }
        // 2. Path is registered but not for this method -> 405 with Allow.
        std::string allow;
        for (HttpMethod m : methods_for(request.path)) {
            if (!allow.empty()) allow += ", ";
            allow += to_string(m);
        }
        HttpResponse r = HttpResponse::make_error(405, request.keep_alive);
        if (!allow.empty()) r.set_header("Allow", allow);
        return r;
    }

    // 3. Fall back to static file serving for GET/HEAD.
    if (static_handler_ &&
        (request.method == HttpMethod::Get || request.method == HttpMethod::Head)) {
        return static_handler_->serve(request);
    }

    // 4. Nothing matched.
    if (static_handler_) {
        // A non-GET/HEAD method against the static tree is "method not allowed".
        HttpResponse r = HttpResponse::make_error(405, request.keep_alive);
        r.set_header("Allow", "GET, HEAD");
        return r;
    }
    return HttpResponse::make_error(404, request.keep_alive);
}

}  // namespace celerity
