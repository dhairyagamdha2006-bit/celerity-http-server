#include "celerity/http_parser.hpp"

#include <cctype>

namespace celerity {

namespace {

// RFC 7230 token characters ("tchar"). Used to validate method and header names.
bool is_tchar(unsigned char c) {
    if (std::isalnum(c)) return true;
    switch (c) {
        case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
        case '+': case '-': case '.': case '^': case '_': case '`': case '|':
        case '~':
            return true;
        default:
            return false;
    }
}

bool is_valid_token(std::string_view s) {
    if (s.empty()) return false;
    for (unsigned char c : s) {
        if (!is_tchar(c)) return false;
    }
    return true;
}

// Trim optional leading/trailing whitespace (SP/HTAB) from a header value.
std::string_view trim_ows(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

std::string to_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

void HttpParser::reset() {
    state_ = State::RequestLine;
    request_ = HttpRequest{};
    cursor_ = 0;
    header_bytes_ = 0;
    consumed_ = 0;
    content_length_ = 0;
    has_content_length_ = false;
    error_status_ = 400;
    error_reason_.clear();
}

ParseStatus HttpParser::fail(int status, std::string reason) {
    state_ = State::Failed;
    error_status_ = status;
    error_reason_ = std::move(reason);
    return ParseStatus::Error;
}

bool HttpParser::parse_request_line(std::string_view line) {
    // Form: METHOD SP request-target SP HTTP-version
    std::size_t sp1 = line.find(' ');
    if (sp1 == std::string_view::npos) { fail(400, "malformed request line"); return false; }
    std::size_t sp2 = line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos) { fail(400, "malformed request line"); return false; }

    std::string_view method = line.substr(0, sp1);
    std::string_view target = line.substr(sp1 + 1, sp2 - sp1 - 1);
    std::string_view version = line.substr(sp2 + 1);

    if (method.empty() || target.empty() || version.empty()) {
        fail(400, "malformed request line"); return false;
    }
    if (!is_valid_token(method)) { fail(400, "invalid method token"); return false; }

    request_.method_text = std::string(method);
    request_.method = method_from_token(method);

    // Version: "HTTP/<digit>.<digit>".
    if (version.size() != 8 || version.substr(0, 5) != "HTTP/" ||
        !std::isdigit(static_cast<unsigned char>(version[5])) || version[6] != '.' ||
        !std::isdigit(static_cast<unsigned char>(version[7]))) {
        fail(400, "malformed HTTP version"); return false;
    }
    request_.http_major = version[5] - '0';
    request_.http_minor = version[7] - '0';
    if (request_.http_major != 1) { fail(505, "unsupported HTTP version"); return false; }

    // Only origin-form targets are supported ("/path?query").
    if (target.front() != '/') { fail(400, "unsupported request target"); return false; }
    request_.target = std::string(target);
    std::size_t qpos = target.find('?');
    if (qpos == std::string_view::npos) {
        request_.path = std::string(target);
    } else {
        request_.path = std::string(target.substr(0, qpos));
        request_.query = std::string(target.substr(qpos + 1));
    }
    return true;
}

bool HttpParser::parse_header_line(std::string_view line) {
    std::size_t colon = line.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        fail(400, "malformed header"); return false;
    }
    std::string_view name = line.substr(0, colon);
    // No whitespace allowed between the field name and the colon (RFC 7230 3.2.4).
    if (!is_valid_token(name)) { fail(400, "invalid header name"); return false; }
    std::string_view value = trim_ows(line.substr(colon + 1));
    request_.headers.emplace_back(std::string(name), std::string(value));
    return true;
}

void HttpParser::finalize_headers_metadata() {
    // Chunked / other transfer codings are not implemented.
    if (request_.has_header("Transfer-Encoding")) {
        fail(501, "transfer-encoding unsupported");
        return;
    }

    // Content-Length: must appear at most once and be a valid number within the
    // body cap.
    int cl_count = 0;
    std::string_view cl_value;
    for (const auto& [k, v] : request_.headers) {
        if (k.size() == 14) {
            std::string lk = to_lower(k);
            if (lk == "content-length") {
                ++cl_count;
                cl_value = v;
            }
        }
    }
    if (cl_count > 1) { fail(400, "multiple content-length"); return; }
    if (cl_count == 1) {
        if (cl_value.empty()) { fail(400, "empty content-length"); return; }
        std::size_t val = 0;
        for (char c : cl_value) {
            if (!std::isdigit(static_cast<unsigned char>(c))) {
                fail(400, "non-numeric content-length"); return;
            }
            val = val * 10 + static_cast<std::size_t>(c - '0');
            if (val > limits_.max_body_bytes) { fail(413, "request body too large"); return; }
        }
        content_length_ = val;
        has_content_length_ = true;
    }

    // Keep-alive: HTTP/1.1 defaults to keep-alive, HTTP/1.0 to close. The
    // Connection header overrides the default.
    request_.keep_alive = (request_.http_major == 1 && request_.http_minor >= 1);
    if (auto conn = request_.header("Connection")) {
        std::string lower = to_lower(*conn);
        if (lower.find("close") != std::string::npos) {
            request_.keep_alive = false;
        } else if (lower.find("keep-alive") != std::string::npos) {
            request_.keep_alive = true;
        }
    }
}

ParseStatus HttpParser::parse(std::string_view buffer) {
    if (state_ == State::Done) return ParseStatus::Complete;
    if (state_ == State::Failed) return ParseStatus::Error;

    // --- request line ---
    if (state_ == State::RequestLine) {
        std::size_t eol = buffer.find("\r\n", cursor_);
        if (eol == std::string_view::npos) {
            if (buffer.size() - cursor_ > limits_.max_request_line_bytes) {
                return fail(414, "request line too long");
            }
            return ParseStatus::NeedMore;
        }
        std::size_t line_len = eol - cursor_;
        if (line_len > limits_.max_request_line_bytes) {
            return fail(414, "request line too long");
        }
        if (!parse_request_line(buffer.substr(cursor_, line_len))) {
            return ParseStatus::Error;
        }
        cursor_ = eol + 2;
        state_ = State::Headers;
    }

    // --- header lines ---
    while (state_ == State::Headers) {
        std::size_t eol = buffer.find("\r\n", cursor_);
        if (eol == std::string_view::npos) {
            if ((buffer.size() - cursor_) + header_bytes_ > limits_.max_header_bytes) {
                return fail(431, "header block too large");
            }
            return ParseStatus::NeedMore;
        }
        std::size_t line_len = eol - cursor_;
        if (line_len == 0) {
            // Blank line terminates the header block.
            cursor_ = eol + 2;
            finalize_headers_metadata();
            if (state_ == State::Failed) return ParseStatus::Error;
            state_ = State::Body;
            break;
        }
        header_bytes_ += line_len + 2;
        if (header_bytes_ > limits_.max_header_bytes) {
            return fail(431, "header block too large");
        }
        if (request_.headers.size() >= limits_.max_header_count) {
            return fail(431, "too many header fields");
        }
        if (!parse_header_line(buffer.substr(cursor_, line_len))) {
            return ParseStatus::Error;
        }
        cursor_ = eol + 2;
    }

    // --- body ---
    if (state_ == State::Body) {
        std::size_t available = buffer.size() - cursor_;
        if (available < content_length_) {
            return ParseStatus::NeedMore;
        }
        request_.body.assign(buffer.substr(cursor_, content_length_));
        cursor_ += content_length_;
        consumed_ = cursor_;
        state_ = State::Done;
        return ParseStatus::Complete;
    }

    return ParseStatus::NeedMore;
}

}  // namespace celerity
