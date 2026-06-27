#pragma once

#include "celerity/file_descriptor.hpp"

namespace celerity {

// Classic "self-pipe trick": a pipe whose read end is registered with the poller.
// Any thread can call notify() to write a byte, which makes the read end readable
// and wakes the (possibly blocked) event loop. Used for two things:
//   1. worker threads signaling "a response is ready to write" back to the loop,
//   2. the signal handler / shutdown path waking the loop to exit.
//
// A pipe is used instead of Linux's eventfd specifically so the same code works
// on macOS, where eventfd does not exist.
class Waker {
public:
    Waker();

    // The fd the event loop should watch for readability.
    int read_fd() const { return read_.get(); }

    // Wake the loop. Safe to call from any thread. Coalesces: many notify() calls
    // may be drained by a single drain().
    void notify();

    // Drain all pending wake bytes after the loop observes readability.
    void drain();

private:
    FileDescriptor read_;
    FileDescriptor write_;
};

}  // namespace celerity
