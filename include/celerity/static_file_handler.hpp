#pragma once

#include <string>

#include "celerity/http_request.hpp"
#include "celerity/http_response.hpp"

namespace celerity {

// Serves files from a fixed root directory with directory-traversal protection.
//
// The handler refuses to serve anything outside the configured root: the request
// path is URL-decoded, lexically normalized (resolving "." and ".." without
// touching the filesystem), and the final resolved path is verified to stay
// within the canonical root. This blocks classic "/../../etc/passwd" attacks
// even through encoded ("%2e%2e") or absolute paths.
class StaticFileHandler {
public:
    StaticFileHandler(std::string root, std::size_t max_file_bytes);

    // Build a response for `request`. On success returns 200 with the file body
    // (or headers only for HEAD). Returns 404 if not found, 403 on a traversal
    // attempt, 405 for non-GET/HEAD, 500 on read failure.
    HttpResponse serve(const HttpRequest& request) const;

    // Exposed for unit testing: returns the absolute on-disk path that `url_path`
    // maps to, or empty string if it would escape the root (traversal). Does not
    // require the file to exist.
    std::string resolve_path(std::string_view url_path) const;

private:
    std::string root_;            // canonical absolute root directory
    std::size_t max_file_bytes_;  // refuse to serve files larger than this
};

// URL-decode a percent-encoded string ("%20" -> " "). Returns false if the input
// contains a malformed escape or an embedded NUL byte.
bool url_decode(std::string_view in, std::string& out);

// Lexically normalize a '/'-separated path, resolving "." and "..". Returns
// false if the path escapes above the root (a leading "..").
bool normalize_path(std::string_view path, std::string& out);

}  // namespace celerity
