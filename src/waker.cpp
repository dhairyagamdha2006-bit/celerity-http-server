#include "celerity/waker.hpp"

#include <unistd.h>

#include <cerrno>
#include <stdexcept>

#include "celerity/socket_util.hpp"

namespace celerity {

Waker::Waker() {
    int fds[2];
    if (::pipe(fds) != 0) {
        throw std::runtime_error("Waker: pipe() failed");
    }
    read_.reset(fds[0]);
    write_.reset(fds[1]);
    // Non-blocking so notify() never blocks the calling thread and drain() can
    // loop until empty without stalling the event loop.
    set_nonblocking(read_.get());
    set_nonblocking(write_.get());
    set_cloexec(read_.get());
    set_cloexec(write_.get());
}

void Waker::notify() {
    const unsigned char byte = 1;
    // EAGAIN means the pipe buffer is already full of pending wakeups, which is
    // fine: the loop will be woken regardless. EINTR -> retry once via loop.
    for (;;) {
        ssize_t n = ::write(write_.get(), &byte, 1);
        if (n >= 0) return;
        if (errno == EINTR) continue;
        return;  // EAGAIN or closed: nothing useful to do
    }
}

void Waker::drain() {
    unsigned char buf[256];
    for (;;) {
        ssize_t n = ::read(read_.get(), buf, sizeof(buf));
        if (n > 0) {
            if (static_cast<std::size_t>(n) < sizeof(buf)) return;
            continue;  // maybe more
        }
        if (n < 0 && errno == EINTR) continue;
        return;  // EAGAIN (drained) or 0
    }
}

}  // namespace celerity
