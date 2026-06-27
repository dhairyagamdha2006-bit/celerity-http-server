#include "celerity/thread_pool.hpp"

#include <atomic>
#include <chrono>
#include <numeric>
#include <thread>
#include <vector>

#include "test_framework.hpp"

using namespace celerity;

TEST("submit runs work and returns results via futures") {
    ThreadPool pool(4);
    std::vector<std::future<int>> futures;
    for (int i = 0; i < 100; ++i) {
        futures.push_back(pool.submit([i] { return i * i; }));
    }
    long long sum = 0;
    for (auto& f : futures) sum += f.get();
    long long expected = 0;
    for (int i = 0; i < 100; ++i) expected += static_cast<long long>(i) * i;
    REQUIRE_EQ(sum, expected);
}

TEST("post executes fire-and-forget tasks") {
    ThreadPool pool(2);
    std::atomic<int> counter{0};
    for (int i = 0; i < 1000; ++i) {
        pool.post([&counter] { counter.fetch_add(1, std::memory_order_relaxed); });
    }
    pool.stop();  // drains all queued tasks before returning
    REQUIRE_EQ(counter.load(), 1000);
}

TEST("submit propagates exceptions through the future") {
    ThreadPool pool(2);
    auto f = pool.submit([]() -> int { throw std::runtime_error("boom"); });
    bool threw = false;
    try {
        f.get();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    REQUIRE(threw);
}

TEST("stop is idempotent and safe to call twice") {
    ThreadPool pool(2);
    pool.post([] {});
    pool.stop();
    pool.stop();  // must not crash or hang
    REQUIRE(true);
}

TEST("pool with arguments forwards them") {
    ThreadPool pool(2);
    auto f = pool.submit([](int a, int b) { return a + b; }, 20, 22);
    REQUIRE_EQ(f.get(), 42);
}

CELERITY_TEST_MAIN()
