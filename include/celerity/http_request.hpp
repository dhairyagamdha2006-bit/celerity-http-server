#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace celerity {

enum class HttpMethod { Get, Head, Post, Put, Delete, Options, Patch, Unknown };

std::string to_string(HttpMethod method);
HttpMethod method_from_token(std::string_view token);

// A fully parsed HTTP/1.1 request. Headers preserve insertion order; lookups are
// case-insensitive per RFC 7230.
struct HttpRequest {
    HttpMethod method = HttpMethod::Unknown;
    std::string method_text;     // raw method token (useful for 501/diagnostics)
    std::string target;          // raw request target, e.g. "/a/b?x=1"
    std::string path;            // decoded path component, e.g. "/a/b"
    std::string query;           // raw query string, e.g. "x=1"
    int http_major = 1;
    int http_minor = 1;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;

    // Whether the connection should be kept alive after this request, derived
    // from the version and the Connection header during parsing.
    bool keep_alive = true;

    // Case-insensitive header lookup.
    std::optional<std::string_view> header(std::string_view name) const;
    bool has_header(std::string_view name) const { return header(name).has_value(); }
};

}  // namespace celerity
