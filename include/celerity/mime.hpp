#pragma once

#include <string>
#include <string_view>

namespace celerity {

// Map a file path's extension to a Content-Type. Falls back to
// "application/octet-stream" for unknown extensions.
std::string_view mime_type_for_path(std::string_view path);

}  // namespace celerity
