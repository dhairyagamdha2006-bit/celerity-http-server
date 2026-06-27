#include "celerity/kqueue_poller.hpp"

#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__)

#include <sys/event.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <stdexcept>
#include <system_error>
#include <unordered_map>

#include "celerity/socket_util.hpp"

namespace celerity {

KqueuePoller::KqueuePoller() {
    int fd = ::kqueue();
    if (fd < 0) {
        throw std::system_error(errno, std::generic_category(), "kqueue");
    }
    set_cloexec(fd);
    kq_.reset(fd);
}

// Translate the change in interest into EV_ADD / EV_DELETE for the READ and
// WRITE filters. kqueue tracks each filter independently, so we only touch the
// filters whose desired state actually changed.
void KqueuePoller::apply(int fd, uint32_t old_interest, uint32_t new_interest) {
    struct kevent changes[2];
    int n = 0;

    bool was_read = old_interest & kReadable;
    bool now_read = new_interest & kReadable;
    if (was_read != now_read) {
        EV_SET(&changes[n++], fd, EVFILT_READ, now_read ? EV_ADD : EV_DELETE, 0, 0,
               nullptr);
    }
    bool was_write = old_interest & kWritable;
    bool now_write = new_interest & kWritable;
    if (was_write != now_write) {
        EV_SET(&changes[n++], fd, EVFILT_WRITE, now_write ? EV_ADD : EV_DELETE, 0, 0,
               nullptr);
    }
    if (n == 0) return;
    if (::kevent(kq_.get(), changes, n, nullptr, 0, nullptr) != 0 && errno != ENOENT) {
        throw std::system_error(errno, std::generic_category(), "kevent change");
    }
}

void KqueuePoller::add(int fd, uint32_t interest) {
    apply(fd, kNone, interest);
    interest_[fd] = interest;
}

void KqueuePoller::modify(int fd, uint32_t interest) {
    uint32_t old = 0;
    auto it = interest_.find(fd);
    if (it != interest_.end()) old = it->second;
    apply(fd, old, interest);
    interest_[fd] = interest;
}

void KqueuePoller::remove(int fd) {
    auto it = interest_.find(fd);
    if (it != interest_.end()) {
        apply(fd, it->second, kNone);
        interest_.erase(it);
    }
}

int KqueuePoller::wait(std::vector<PollEvent>& out, int timeout_ms) {
    constexpr int kMaxEvents = 1024;
    struct kevent events[kMaxEvents];
    struct timespec ts;
    struct timespec* pts = nullptr;
    if (timeout_ms >= 0) {
        ts.tv_sec = timeout_ms / 1000;
        ts.tv_nsec = static_cast<long>(timeout_ms % 1000) * 1000000L;
        pts = &ts;
    }
    int n = ::kevent(kq_.get(), nullptr, 0, events, kMaxEvents, pts);
    if (n < 0) {
        if (errno == EINTR) return 0;
        throw std::system_error(errno, std::generic_category(), "kevent wait");
    }

    // Merge per-filter events into one PollEvent per fd so the event loop sees
    // the same "one ready set per fd" shape it gets from epoll.
    out.clear();
    std::unordered_map<int, std::size_t> index;
    index.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        int fd = static_cast<int>(events[i].ident);
        uint32_t flags = 0;
        if (events[i].filter == EVFILT_READ) flags |= kReadable;
        if (events[i].filter == EVFILT_WRITE) flags |= kWritable;
        if (events[i].flags & EV_EOF) flags |= kHangup;
        if (events[i].flags & EV_ERROR) flags |= kError;

        auto it = index.find(fd);
        if (it == index.end()) {
            index[fd] = out.size();
            out.push_back(PollEvent{fd, flags});
        } else {
            out[it->second].flags |= flags;
        }
    }
    return static_cast<int>(out.size());
}

}  // namespace celerity

#endif
