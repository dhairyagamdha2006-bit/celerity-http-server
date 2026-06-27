#pragma once

#include <fcntl.h>

namespace celerity {

// Put an fd into non-blocking mode. Returns false on failure.
inline bool set_nonblocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

// Set close-on-exec so child processes don't inherit the fd.
inline bool set_cloexec(int fd) {
    int flags = ::fcntl(fd, F_GETFD, 0);
    if (flags < 0) return false;
    return ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

}  // namespace celerity
