#pragma once

#include <condition_variable>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace celerity {

// A fixed-size pool of worker threads draining a shared task queue.
//
// In Celerity the single event-loop thread submits "process this parsed request"
// tasks here so that routing and (potentially blocking) static-file reads run
// concurrently and never stall the reactor. It is a general-purpose pool though:
// submit() accepts any callable and returns a std::future for the result.
//
// Shutdown is graceful: stop() lets already-queued tasks finish, then joins all
// workers. The destructor calls stop().
class ThreadPool {
public:
    explicit ThreadPool(std::size_t thread_count);
    ~ThreadPool();

    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    // Enqueue a callable; returns a future for its result. Throws if the pool is
    // already stopping.
    template <typename F, typename... Args>
    auto submit(F&& f, Args&&... args)
        -> std::future<std::invoke_result_t<F, Args...>> {
        using Return = std::invoke_result_t<F, Args...>;

        auto task = std::make_shared<std::packaged_task<Return()>>(
            std::bind(std::forward<F>(f), std::forward<Args>(args)...));
        std::future<Return> result = task->get_future();

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (stopping_) {
                throw std::runtime_error("ThreadPool: submit after stop");
            }
            tasks_.emplace([task]() { (*task)(); });
        }
        cv_.notify_one();
        return result;
    }

    // Fire-and-forget enqueue with no future (slightly cheaper; used on the hot
    // path where the worker signals completion through the event loop's waker).
    void post(std::function<void()> task);

    // Stop accepting new tasks, drain the queue, and join workers. Idempotent.
    void stop();

    std::size_t size() const { return workers_.size(); }
    // Approximate number of tasks waiting (for diagnostics/metrics).
    std::size_t pending() const;

private:
    void worker_loop();

    std::vector<std::thread> workers_;
    std::queue<std::function<void()>> tasks_;
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    bool stopping_ = false;
};

}  // namespace celerity
