#pragma once

#if defined(__linux__)

#include "celerity/file_descriptor.hpp"
#include "celerity/poller.hpp"

namespace celerity {

// epoll(7) backed Poller. This is the primary, target implementation: a single
// epoll instance scales to large numbers of connections because epoll_wait()
// returns only the fds that are actually ready (O(ready) rather than O(watched)),
// unlike select()/poll().
class EpollPoller : public Poller {
public:
    EpollPoller();

    void add(int fd, uint32_t interest) override;
    void modify(int fd, uint32_t interest) override;
    void remove(int fd) override;
    int wait(std::vector<PollEvent>& out, int timeout_ms) override;
    const char* name() const override { return "epoll"; }

private:
    FileDescriptor epfd_;
};

}  // namespace celerity

#endif  // __linux__
