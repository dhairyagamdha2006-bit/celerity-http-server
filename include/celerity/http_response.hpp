#pragma once

#include <string>
#include <utility>
#include <vector>

namespace celerity {

// An HTTP response model plus serialization. Construct it, set status/headers/
// body, then call serialize() to get the exact bytes to put on the wire.
class HttpResponse {
public:
    HttpResponse() = default;
    explicit HttpResponse(int status) : status_(status) {}

    HttpResponse& status(int code) { status_ = code; return *this; }
    int status() const { return status_; }

    // Set (replacing any existing value) a header.
    HttpResponse& set_header(std::string name, std::string value);
    // Append a header without replacing (e.g. multiple Set-Cookie).
    HttpResponse& add_header(std::string name, std::string value);

    HttpResponse& set_body(std::string body) { body_ = std::move(body); return *this; }
    HttpResponse& set_content_type(std::string type) {
        return set_header("Content-Type", std::move(type));
    }
    const std::string& body() const { return body_; }

    // Whether the server intends to keep the connection open. Controls the
    // Connection header emitted by serialize().
    HttpResponse& keep_alive(bool value) { keep_alive_ = value; return *this; }
    bool keep_alive() const { return keep_alive_; }

    // Render the full response (status line + headers + CRLF + body). Adds
    // Date, Server, Content-Length and Connection headers automatically if not
    // already present. If `head_only` is true the body is omitted (for HEAD)
    // but Content-Length still reflects the would-be body size.
    std::string serialize(bool head_only = false) const;

    // Canonical reason phrase for a status code ("OK", "Not Found", ...).
    static const char* reason_phrase(int status);

    // Convenience builders for the standard error pages.
    static HttpResponse make_error(int status, bool keep_alive = false);
    static HttpResponse make_text(int status, std::string text, bool keep_alive = true);

private:
    int status_ = 200;
    std::vector<std::pair<std::string, std::string>> headers_;
    std::string body_;
    bool keep_alive_ = true;

    bool has_header(std::string_view name) const;
};

}  // namespace celerity
