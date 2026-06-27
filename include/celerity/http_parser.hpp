#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "celerity/config.hpp"
#include "celerity/http_request.hpp"

namespace celerity {

// Result of feeding bytes to the parser.
enum class ParseStatus {
    NeedMore,   // request is incomplete; feed more bytes
    Complete,   // a full request has been parsed into request()
    Error,      // malformed/unsupported; see error_status() for the HTTP code
};

// Limits the parser enforces. A subset of Config so the parser is testable in
// isolation without constructing a whole server config.
struct ParserLimits {
    std::size_t max_request_line_bytes = 8 * 1024;
    std::size_t max_header_bytes = 32 * 1024;
    std::size_t max_header_count = 100;
    std::size_t max_body_bytes = 1 * 1024 * 1024;

    static ParserLimits from(const Config& c) {
        return ParserLimits{c.max_request_line_bytes, c.max_header_bytes,
                            c.max_header_count, c.max_body_bytes};
    }
};

// Incremental HTTP/1.1 request parser implemented as an explicit state machine.
//
// Usage: append received bytes to a buffer, then call parse(buffer). The parser
// remembers how far it has consumed across calls, so partial reads work: you can
// call it again after more bytes arrive without re-parsing from scratch. On
// Complete, request() holds the parsed request and consumed() tells you how many
// bytes of the buffer belonged to this request (the rest is pipelined/next data).
class HttpParser {
public:
    explicit HttpParser(ParserLimits limits = {}) : limits_(limits) {}

    ParseStatus parse(std::string_view buffer);

    const HttpRequest& request() const { return request_; }
    HttpRequest& request() { return request_; }

    // Bytes from the start of the buffer consumed by the completed request.
    std::size_t consumed() const { return consumed_; }

    // HTTP status code to return when parse() yielded Error (e.g. 400, 413, 501).
    int error_status() const { return error_status_; }
    const std::string& error_reason() const { return error_reason_; }

    // Reset to parse a fresh request on the same (keep-alive) connection.
    void reset();

private:
    enum class State { RequestLine, Headers, Body, Done, Failed };

    ParseStatus fail(int status, std::string reason);
    bool parse_request_line(std::string_view line);
    bool parse_header_line(std::string_view line);
    void finalize_headers_metadata();

    ParserLimits limits_;
    State state_ = State::RequestLine;
    HttpRequest request_;

    std::size_t cursor_ = 0;        // scan position within the current buffer
    std::size_t header_bytes_ = 0;  // accumulated header block size
    std::size_t consumed_ = 0;      // total bytes consumed for the request
    std::size_t content_length_ = 0;
    bool has_content_length_ = false;

    int error_status_ = 400;
    std::string error_reason_;
};

}  // namespace celerity
