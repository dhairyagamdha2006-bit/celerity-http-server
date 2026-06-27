#pragma once

#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__)

#include <unordered_map>

#include "celerity/file_descriptor.hpp"
#include "celerity/poller.hpp"

namespace celerity {

// kqueue(2) backed Poller for macOS/BSD. Provides the same level-triggered
// readiness semantics as the epoll backend so the event loop code is identical
// on both platforms. kqueue tracks read and write "filters" separately, so this
// class remembers each fd's current interest to translate add/modify/remove into
// the right EV_ADD / EV_DELETE changelist entries.
class KqueuePoller : public Poller {
public:
    KqueuePoller();

    void add(int fd, uint32_t interest) override;
    void modify(int fd, uint32_t interest) override;
    void remove(int fd) override;
    int wait(std::vector<PollEvent>& out, int timeout_ms) override;
    const char* name() const override { return "kqueue"; }

private:
    void apply(int fd, uint32_t old_interest, uint32_t new_interest);

    FileDescriptor kq_;
    std::unordered_map<int, uint32_t> interest_;  // fd -> current interest bits
};

}  // namespace celerity

#endif
