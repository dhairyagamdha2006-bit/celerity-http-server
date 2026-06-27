#include "celerity/poller.hpp"

#include <stdexcept>

#if defined(__linux__)
#include "celerity/epoll_poller.hpp"
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__)
#include "celerity/kqueue_poller.hpp"
#endif

namespace celerity {

std::unique_ptr<Poller> Poller::create() {
#if defined(__linux__)
    return std::make_unique<EpollPoller>();
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__)
    return std::make_unique<KqueuePoller>();
#else
#error "No supported readiness backend (need epoll or kqueue) for this platform"
#endif
}

}  // namespace celerity
