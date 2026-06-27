#include "celerity/mime.hpp"

#include <algorithm>
#include <cctype>

namespace celerity {

std::string_view mime_type_for_path(std::string_view path) {
    auto dot = path.rfind('.');
    auto slash = path.rfind('/');
    if (dot == std::string_view::npos ||
        (slash != std::string_view::npos && dot < slash)) {
        return "application/octet-stream";
    }
    std::string ext;
    ext.reserve(path.size() - dot);
    for (std::size_t i = dot + 1; i < path.size(); ++i) {
        ext.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(path[i]))));
    }

    if (ext == "html" || ext == "htm") return "text/html; charset=utf-8";
    if (ext == "css")  return "text/css; charset=utf-8";
    if (ext == "js" || ext == "mjs") return "application/javascript; charset=utf-8";
    if (ext == "json") return "application/json; charset=utf-8";
    if (ext == "txt")  return "text/plain; charset=utf-8";
    if (ext == "xml")  return "application/xml; charset=utf-8";
    if (ext == "csv")  return "text/csv; charset=utf-8";
    if (ext == "svg")  return "image/svg+xml";
    if (ext == "png")  return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "gif")  return "image/gif";
    if (ext == "webp") return "image/webp";
    if (ext == "ico")  return "image/x-icon";
    if (ext == "woff") return "font/woff";
    if (ext == "woff2") return "font/woff2";
    if (ext == "ttf")  return "font/ttf";
    if (ext == "pdf")  return "application/pdf";
    if (ext == "wasm") return "application/wasm";
    return "application/octet-stream";
}

}  // namespace celerity
