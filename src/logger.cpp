#include "celerity/logger.hpp"

#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <thread>

namespace celerity {

namespace {

const char* level_name(LogLevel level) {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info:  return "INFO ";
        case LogLevel::Warn:  return "WARN ";
        case LogLevel::Error: return "ERROR";
    }
    return "?????";
}

// Compact, stable per-thread id for logs (the real std::thread::id ordering is
// implementation-defined and noisy).
unsigned short_thread_id() {
    static std::atomic<unsigned> counter{0};
    thread_local unsigned id = counter.fetch_add(1, std::memory_order_relaxed);
    return id;
}

std::string iso8601_now() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto secs = time_point_cast<seconds>(now);
    auto ms = duration_cast<milliseconds>(now - secs).count();
    std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03lldZ",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                  tm.tm_min, tm.tm_sec, static_cast<long long>(ms));
    return buf;
}

}  // namespace

Logger& Logger::instance() {
    static Logger logger;
    return logger;
}

bool Logger::set_level(std::string_view name) {
    if (name == "trace") { set_level(LogLevel::Trace); return true; }
    if (name == "debug") { set_level(LogLevel::Debug); return true; }
    if (name == "info")  { set_level(LogLevel::Info);  return true; }
    if (name == "warn")  { set_level(LogLevel::Warn);  return true; }
    if (name == "error") { set_level(LogLevel::Error); return true; }
    return false;
}

void Logger::log(LogLevel level, std::string_view message) {
    std::string line;
    line.reserve(message.size() + 48);
    line += iso8601_now();
    line += ' ';
    line += level_name(level);
    line += " [tid=";
    line += std::to_string(short_thread_id());
    line += "] ";
    line.append(message.data(), message.size());
    line += '\n';

    std::lock_guard<std::mutex> lock(mutex_);
    std::fwrite(line.data(), 1, line.size(), stderr);
    std::fflush(stderr);
}

}  // namespace celerity
