#include "celerity/http_request.hpp"

#include <algorithm>
#include <cctype>

namespace celerity {

std::string to_string(HttpMethod method) {
    switch (method) {
        case HttpMethod::Get:     return "GET";
        case HttpMethod::Head:    return "HEAD";
        case HttpMethod::Post:    return "POST";
        case HttpMethod::Put:     return "PUT";
        case HttpMethod::Delete:  return "DELETE";
        case HttpMethod::Options: return "OPTIONS";
        case HttpMethod::Patch:   return "PATCH";
        case HttpMethod::Unknown: return "UNKNOWN";
    }
    return "UNKNOWN";
}

HttpMethod method_from_token(std::string_view token) {
    if (token == "GET")     return HttpMethod::Get;
    if (token == "HEAD")    return HttpMethod::Head;
    if (token == "POST")    return HttpMethod::Post;
    if (token == "PUT")     return HttpMethod::Put;
    if (token == "DELETE")  return HttpMethod::Delete;
    if (token == "OPTIONS") return HttpMethod::Options;
    if (token == "PATCH")   return HttpMethod::Patch;
    return HttpMethod::Unknown;
}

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
}  // namespace

std::optional<std::string_view> HttpRequest::header(std::string_view name) const {
    for (const auto& [key, value] : headers) {
        if (iequals(key, name)) return std::string_view(value);
    }
    return std::nullopt;
}

}  // namespace celerity
