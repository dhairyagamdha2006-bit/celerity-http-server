#include "celerity/epoll_poller.hpp"

#if defined(__linux__)

#include <sys/epoll.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <system_error>

namespace celerity {

namespace {
uint32_t to_epoll(uint32_t interest) {
    uint32_t ev = 0;
    if (interest & kReadable) ev |= EPOLLIN;
    if (interest & kWritable) ev |= EPOLLOUT;
    return ev;  // level-triggered (no EPOLLET)
}

uint32_t from_epoll(uint32_t ev) {
    uint32_t flags = 0;
    if (ev & EPOLLIN) flags |= kReadable;
    if (ev & EPOLLOUT) flags |= kWritable;
    if (ev & EPOLLERR) flags |= kError;
    if (ev & (EPOLLHUP | EPOLLRDHUP)) flags |= kHangup;
    return flags;
}
}  // namespace

EpollPoller::EpollPoller() {
    int fd = ::epoll_create1(EPOLL_CLOEXEC);
    if (fd < 0) {
        throw std::system_error(errno, std::generic_category(), "epoll_create1");
    }
    epfd_.reset(fd);
}

void EpollPoller::add(int fd, uint32_t interest) {
    epoll_event ev{};
    // Only ask for EPOLLRDHUP (peer half-close) when we are reading; requesting
    // it on a write-only registration would spin the loop if a half-closed peer
    // keeps a write backlog pending.
    ev.events = to_epoll(interest);
    if (interest & kReadable) ev.events |= EPOLLRDHUP;
    ev.data.fd = fd;
    if (::epoll_ctl(epfd_.get(), EPOLL_CTL_ADD, fd, &ev) != 0) {
        throw std::system_error(errno, std::generic_category(), "epoll_ctl ADD");
    }
}

void EpollPoller::modify(int fd, uint32_t interest) {
    epoll_event ev{};
    ev.events = to_epoll(interest);
    if (interest & kReadable) ev.events |= EPOLLRDHUP;
    ev.data.fd = fd;
    if (::epoll_ctl(epfd_.get(), EPOLL_CTL_MOD, fd, &ev) != 0) {
        throw std::system_error(errno, std::generic_category(), "epoll_ctl MOD");
    }
}

void EpollPoller::remove(int fd) {
    // Closing the fd already removes it from the epoll set; ENOENT is harmless.
    if (::epoll_ctl(epfd_.get(), EPOLL_CTL_DEL, fd, nullptr) != 0 && errno != ENOENT) {
        // Best-effort; not fatal.
    }
}

int EpollPoller::wait(std::vector<PollEvent>& out, int timeout_ms) {
    constexpr int kMaxEvents = 1024;
    epoll_event events[kMaxEvents];
    int n = ::epoll_wait(epfd_.get(), events, kMaxEvents, timeout_ms);
    if (n < 0) {
        if (errno == EINTR) return 0;
        throw std::system_error(errno, std::generic_category(), "epoll_wait");
    }
    out.clear();
    out.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        out.push_back(PollEvent{events[i].data.fd, from_epoll(events[i].events)});
    }
    return n;
}

}  // namespace celerity

#endif  // __linux__
