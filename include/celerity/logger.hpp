#pragma once

#include <atomic>
#include <mutex>
#include <sstream>
#include <string>
#include <string_view>

namespace celerity {

enum class LogLevel { Trace = 0, Debug = 1, Info = 2, Warn = 3, Error = 4 };

// Minimal thread-safe structured logger. Lines look like:
//
//   2026-06-26T12:00:00.123Z INFO  [tid=7] message key=value key2=value2
//
// The single global instance is fine for a server: logging is not on the hot
// path of the benchmark (access logs can be toggled by level), and a mutex
// around the final write keeps interleaved lines from different threads intact.
class Logger {
public:
    static Logger& instance();

    void set_level(LogLevel level) { level_.store(level, std::memory_order_relaxed); }
    bool set_level(std::string_view name);  // parse "info" etc.; false if unknown
    LogLevel level() const { return level_.load(std::memory_order_relaxed); }
    bool enabled(LogLevel level) const { return level >= this->level(); }

    // Emit an already-formatted message at `level`.
    void log(LogLevel level, std::string_view message);

private:
    Logger() = default;
    std::atomic<LogLevel> level_{LogLevel::Info};
    std::mutex mutex_;
};

// A small ostringstream-backed line builder so call sites can write:
//   CELERITY_LOG(Info) << "started" << " port=" << port;
// The line is flushed to the logger in the destructor (only if the level is
// enabled, so a disabled level costs ~nothing).
class LogLine {
public:
    LogLine(LogLevel level, bool enabled) : level_(level), enabled_(enabled) {}
    ~LogLine() {
        if (enabled_) {
            Logger::instance().log(level_, stream_.str());
        }
    }

    template <typename T>
    LogLine& operator<<(const T& value) {
        if (enabled_) stream_ << value;
        return *this;
    }

private:
    LogLevel level_;
    bool enabled_;
    std::ostringstream stream_;
};

}  // namespace celerity

#define CELERITY_LOG(lvl)                                            \
    ::celerity::LogLine(::celerity::LogLevel::lvl,                   \
                        ::celerity::Logger::instance().enabled(      \
                            ::celerity::LogLevel::lvl))
