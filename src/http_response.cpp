#include "celerity/http_response.hpp"

#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace celerity {

namespace {

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

// RFC 7231 IMF-fixdate, e.g. "Sun, 06 Nov 1994 08:49:37 GMT".
std::string http_date_now() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t, &tm);
    static const char* days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                   "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%s, %02d %s %04d %02d:%02d:%02d GMT",
                  days[tm.tm_wday], tm.tm_mday, months[tm.tm_mon],
                  tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

}  // namespace

HttpResponse& HttpResponse::set_header(std::string name, std::string value) {
    for (auto& [k, v] : headers_) {
        if (iequals(k, name)) {
            v = std::move(value);
            return *this;
        }
    }
    headers_.emplace_back(std::move(name), std::move(value));
    return *this;
}

HttpResponse& HttpResponse::add_header(std::string name, std::string value) {
    headers_.emplace_back(std::move(name), std::move(value));
    return *this;
}

bool HttpResponse::has_header(std::string_view name) const {
    for (const auto& [k, v] : headers_) {
        if (iequals(k, name)) return true;
    }
    return false;
}

const char* HttpResponse::reason_phrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 206: return "Partial Content";
        case 301: return "Moved Permanently";
        case 302: return "Found";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 408: return "Request Timeout";
        case 411: return "Length Required";
        case 413: return "Payload Too Large";
        case 414: return "URI Too Long";
        case 431: return "Request Header Fields Too Large";
        case 500: return "Internal Server Error";
        case 501: return "Not Implemented";
        case 503: return "Service Unavailable";
        case 505: return "HTTP Version Not Supported";
        default:  return "Unknown";
    }
}

std::string HttpResponse::serialize(bool head_only) const {
    std::string out;
    out.reserve(body_.size() + 256);

    out += "HTTP/1.1 ";
    out += std::to_string(status_);
    out += ' ';
    out += reason_phrase(status_);
    out += "\r\n";

    // Auto-populate standard headers if the caller didn't set them.
    if (!has_header("Date")) {
        out += "Date: " + http_date_now() + "\r\n";
    }
    if (!has_header("Server")) {
        out += "Server: Celerity\r\n";
    }
    for (const auto& [k, v] : headers_) {
        out += k;
        out += ": ";
        out += v;
        out += "\r\n";
    }
    if (!has_header("Content-Length")) {
        out += "Content-Length: " + std::to_string(body_.size()) + "\r\n";
    }
    if (!has_header("Connection")) {
        out += keep_alive_ ? "Connection: keep-alive\r\n" : "Connection: close\r\n";
    }
    out += "\r\n";
    if (!head_only) {
        out += body_;
    }
    return out;
}

HttpResponse HttpResponse::make_error(int status, bool keep_alive) {
    HttpResponse r(status);
    r.keep_alive(keep_alive);
    r.set_content_type("text/html; charset=utf-8");
    std::string phrase = reason_phrase(status);
    std::string body =
        "<!DOCTYPE html>\n<html><head><title>" + std::to_string(status) + " " +
        phrase + "</title></head><body>\n<h1>" + std::to_string(status) + " " +
        phrase + "</h1>\n<p>Celerity HTTP Server</p>\n</body></html>\n";
    r.set_body(std::move(body));
    return r;
}

HttpResponse HttpResponse::make_text(int status, std::string text, bool keep_alive) {
    HttpResponse r(status);
    r.keep_alive(keep_alive);
    r.set_content_type("text/plain; charset=utf-8");
    r.set_body(std::move(text));
    return r;
}

}  // namespace celerity
