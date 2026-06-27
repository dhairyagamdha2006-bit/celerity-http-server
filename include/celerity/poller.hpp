#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace celerity {

// Interest/readiness flags. Combined as a bitmask. Read/Write are what callers
// register; Error/Hangup are only ever *reported* (you cannot register for them,
// they always come for free).
enum Interest : uint32_t {
    kNone = 0,
    kReadable = 1u << 0,
    kWritable = 1u << 1,
    kError = 1u << 2,
    kHangup = 1u << 3,
};

struct PollEvent {
    int fd = -1;
    uint32_t flags = kNone;  // which Interest bits are ready
};

// Abstract readiness notifier. The event loop talks only to this interface; the
// concrete backend is epoll on Linux and kqueue on macOS/BSD. Level-triggered
// semantics: an fd that stays readable/writable keeps being reported until the
// condition clears, which keeps the connection state machine simple and correct.
class Poller {
public:
    virtual ~Poller() = default;

    // Start watching `fd` for the given interest bits.
    virtual void add(int fd, uint32_t interest) = 0;
    // Change the interest bits for an already-watched `fd`.
    virtual void modify(int fd, uint32_t interest) = 0;
    // Stop watching `fd`.
    virtual void remove(int fd) = 0;

    // Block until at least one fd is ready or `timeout_ms` elapses (-1 = forever).
    // Fills `out` with ready events and returns the count. EINTR is handled
    // internally (returns 0).
    virtual int wait(std::vector<PollEvent>& out, int timeout_ms) = 0;

    // Backend name for logging ("epoll" / "kqueue").
    virtual const char* name() const = 0;

    // Construct the best poller for the current platform.
    static std::unique_ptr<Poller> create();
};

}  // namespace celerity
