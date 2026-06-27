#include "celerity/config.hpp"

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

namespace celerity {

namespace {

// Parse "--flag value" / "--flag=value" pairs. Returns the value string for
// `flag` if argv[i] matches, advancing i past the value when needed.
bool match_value(int argc, char** argv, int& i, const char* flag,
                std::string& value) {
    std::string arg = argv[i];
    std::string prefix = std::string(flag) + "=";
    if (arg.rfind(prefix, 0) == 0) {
        value = arg.substr(prefix.size());
        return true;
    }
    if (arg == flag) {
        if (i + 1 >= argc) return false;
        value = argv[++i];
        return true;
    }
    return false;
}

}  // namespace

std::size_t Config::effective_workers() const {
    if (worker_threads > 0) return worker_threads;
    unsigned hw = std::thread::hardware_concurrency();
    return hw > 0 ? hw : 4;
}

void Config::print_usage(const char* prog) {
    std::cout <<
        "Celerity HTTP Server\n"
        "Usage: " << prog << " [options]\n\n"
        "Options:\n"
        "  --host <addr>          Bind address (default 0.0.0.0)\n"
        "  --port <n>             Listen port (default 8080)\n"
        "  --public-dir <path>    Static file root (default ./public)\n"
        "  --workers <n>          Worker threads (0 = auto, default auto)\n"
        "  --max-body <bytes>     Max request body size (default 1048576)\n"
        "  --keep-alive <secs>    Idle keep-alive timeout (default 30)\n"
        "  --log-level <level>    trace|debug|info|warn|error (default info)\n"
        "  -h, --help             Show this help\n";
}

bool Config::from_args(int argc, char** argv, Config& out, bool& show_help) {
    show_help = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        std::string value;
        if (arg == "-h" || arg == "--help") {
            show_help = true;
            return true;
        } else if (match_value(argc, argv, i, "--host", value)) {
            out.host = value;
        } else if (match_value(argc, argv, i, "--port", value)) {
            out.port = static_cast<uint16_t>(std::strtoul(value.c_str(), nullptr, 10));
        } else if (match_value(argc, argv, i, "--public-dir", value)) {
            out.public_dir = value;
        } else if (match_value(argc, argv, i, "--workers", value)) {
            out.worker_threads = std::strtoul(value.c_str(), nullptr, 10);
        } else if (match_value(argc, argv, i, "--max-body", value)) {
            out.max_body_bytes = std::strtoull(value.c_str(), nullptr, 10);
        } else if (match_value(argc, argv, i, "--keep-alive", value)) {
            out.keep_alive_timeout_secs = std::atoi(value.c_str());
        } else if (match_value(argc, argv, i, "--log-level", value)) {
            out.log_level = value;
        } else {
            std::cerr << "Unknown or malformed argument: " << arg << "\n";
            return false;
        }
    }
    return true;
}

}  // namespace celerity
