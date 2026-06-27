#include "celerity/static_file_handler.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "celerity/file_descriptor.hpp"
#include "celerity/mime.hpp"

namespace celerity {

namespace {
int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

enum class MapResult { Ok, BadEncoding, Traversal };

// Decode + lexically normalize a URL path into a rooted, traversal-free path
// (always begins with '/'). Pure string work — no filesystem access.
MapResult decode_and_normalize(std::string_view url_path, std::string& norm) {
    std::string decoded;
    if (!url_decode(url_path, decoded)) return MapResult::BadEncoding;
    if (!normalize_path(decoded, norm)) return MapResult::Traversal;
    return MapResult::Ok;
}
}  // namespace

bool url_decode(std::string_view in, std::string& out) {
    out.clear();
    out.reserve(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '%') {
            if (i + 2 >= in.size()) return false;
            int hi = hex_value(in[i + 1]);
            int lo = hex_value(in[i + 2]);
            if (hi < 0 || lo < 0) return false;
            char decoded = static_cast<char>((hi << 4) | lo);
            if (decoded == '\0') return false;  // reject encoded NUL
            out.push_back(decoded);
            i += 2;
        } else if (c == '\0') {
            return false;
        } else {
            out.push_back(c);
        }
    }
    return true;
}

bool normalize_path(std::string_view path, std::string& out) {
    std::vector<std::string_view> stack;
    std::size_t i = 0;
    while (i < path.size()) {
        // Skip consecutive slashes.
        while (i < path.size() && path[i] == '/') ++i;
        std::size_t start = i;
        while (i < path.size() && path[i] != '/') ++i;
        if (i == start) break;
        std::string_view comp = path.substr(start, i - start);
        if (comp == ".") {
            continue;
        } else if (comp == "..") {
            if (stack.empty()) return false;  // escapes above root
            stack.pop_back();
        } else {
            stack.push_back(comp);
        }
    }
    out.clear();
    out.push_back('/');
    for (std::size_t k = 0; k < stack.size(); ++k) {
        out += stack[k];
        if (k + 1 < stack.size()) out.push_back('/');
    }
    // Preserve a trailing slash (directory request) from the original path.
    if (!path.empty() && path.back() == '/' && out.back() != '/') {
        out.push_back('/');
    }
    return true;
}

StaticFileHandler::StaticFileHandler(std::string root, std::size_t max_file_bytes)
    : max_file_bytes_(max_file_bytes) {
    // Canonicalize the root once so containment checks compare against a real,
    // absolute path. If it does not exist yet, keep the raw value (serve() will
    // simply 404 everything).
    char resolved[PATH_MAX];
    if (::realpath(root.c_str(), resolved) != nullptr) {
        root_ = resolved;
    } else {
        root_ = std::move(root);
    }
}

std::string StaticFileHandler::resolve_path(std::string_view url_path) const {
    std::string norm;
    if (decode_and_normalize(url_path, norm) != MapResult::Ok) return {};
    return root_ + norm;
}

HttpResponse StaticFileHandler::serve(const HttpRequest& request) const {
    const bool head = request.method == HttpMethod::Head;
    if (request.method != HttpMethod::Get && !head) {
        HttpResponse r = HttpResponse::make_error(405, request.keep_alive);
        r.set_header("Allow", "GET, HEAD");
        return r;
    }

    std::string norm;
    switch (decode_and_normalize(request.path, norm)) {
        case MapResult::BadEncoding:
            return HttpResponse::make_error(400, request.keep_alive);
        case MapResult::Traversal:
            return HttpResponse::make_error(403, request.keep_alive);
        case MapResult::Ok:
            break;
    }

    std::string fs_path = root_ + norm;
    const bool dir_request = !norm.empty() && norm.back() == '/';
    if (dir_request) fs_path += "index.html";

    // Resolve symlinks and verify the final path is still inside the root. This
    // also serves as the existence check (realpath fails for missing files).
    char resolved[PATH_MAX];
    if (::realpath(fs_path.c_str(), resolved) == nullptr) {
        return HttpResponse::make_error(404, request.keep_alive);
    }
    std::string real(resolved);
    if (real != root_ &&
        (real.size() <= root_.size() || real.compare(0, root_.size(), root_) != 0 ||
         real[root_.size()] != '/')) {
        return HttpResponse::make_error(403, request.keep_alive);
    }

    FileDescriptor fd(::open(real.c_str(), O_RDONLY | O_CLOEXEC));
    if (!fd) {
        return HttpResponse::make_error(404, request.keep_alive);
    }

    struct stat st{};
    if (::fstat(fd.get(), &st) != 0) {
        return HttpResponse::make_error(500, request.keep_alive);
    }
    if (S_ISDIR(st.st_mode)) {
        // A directory without a trailing slash: try its index.html.
        FileDescriptor index(::open((real + "/index.html").c_str(), O_RDONLY | O_CLOEXEC));
        if (!index) return HttpResponse::make_error(404, request.keep_alive);
        struct stat ist{};
        if (::fstat(index.get(), &ist) != 0 || !S_ISREG(ist.st_mode)) {
            return HttpResponse::make_error(404, request.keep_alive);
        }
        fd = std::move(index);
        st = ist;
        real += "/index.html";
    } else if (!S_ISREG(st.st_mode)) {
        return HttpResponse::make_error(404, request.keep_alive);
    }

    if (static_cast<std::size_t>(st.st_size) > max_file_bytes_) {
        return HttpResponse::make_error(413, request.keep_alive);
    }

    HttpResponse response(200);
    response.keep_alive(request.keep_alive);
    response.set_content_type(std::string(mime_type_for_path(real)));

    if (head) {
        response.set_header("Content-Length", std::to_string(st.st_size));
        return response;
    }

    std::string body;
    body.resize(static_cast<std::size_t>(st.st_size));
    std::size_t off = 0;
    while (off < body.size()) {
        ssize_t n = ::read(fd.get(), body.data() + off, body.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            return HttpResponse::make_error(500, request.keep_alive);
        }
        if (n == 0) break;  // truncated under us; serve what we have
        off += static_cast<std::size_t>(n);
    }
    body.resize(off);
    response.set_body(std::move(body));
    return response;
}

}  // namespace celerity
