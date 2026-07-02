/// @file test_mutex_pool.cpp
/// @brief Unit tests for the V1 Mutex Thread Pool.

#include "logsearcher/pool_v1/mutex_thread_pool.hpp"

#include <gtest/gtest.h>
#include <atomic>
#include <chrono>
#include <numeric>
#include <vector>

using namespace logsearcher::v1;

TEST(MutexThreadPool, ExecutesSubmittedTasks) {
    MutexThreadPool pool(4);

    std::atomic<int> counter{0};
    std::vector<std::future<void>> futures;

    for (int i = 0; i < 100; ++i) {
        futures.push_back(pool.submit([&counter] {
            counter.fetch_add(1, std::memory_order_relaxed);
        }));
    }

    for (auto& f : futures) {
        f.get();
    }

    EXPECT_EQ(counter.load(), 100);
}

TEST(MutexThreadPool, ReturnsFutureResults) {
    MutexThreadPool pool(2);

    auto future = pool.submit([] {
        return 42;
    });

    EXPECT_EQ(future.get(), 42);
}

TEST(MutexThreadPool, PropagatesExceptions) {
    MutexThreadPool pool(2);

    auto future = pool.submit([] {
        throw std::runtime_error("test error");
        return 0;
    });

    EXPECT_THROW(future.get(), std::runtime_error);
}

TEST(MutexThreadPool, HandlesHighContention) {
    MutexThreadPool pool(8);

    std::atomic<int> counter{0};
    constexpr int NUM_TASKS = 10000;

    std::vector<std::future<void>> futures;
    futures.reserve(NUM_TASKS);

    for (int i = 0; i < NUM_TASKS; ++i) {
        futures.push_back(pool.submit([&counter] {
            counter.fetch_add(1, std::memory_order_relaxed);
        }));
    }

    for (auto& f : futures) {
        f.get();
    }

    EXPECT_EQ(counter.load(), NUM_TASKS);
}

TEST(MutexThreadPool, SingleThreadWorks) {
    MutexThreadPool pool(1);

    auto f1 = pool.submit([] { return 1; });
    auto f2 = pool.submit([] { return 2; });
    auto f3 = pool.submit([] { return 3; });

    EXPECT_EQ(f1.get(), 1);
    EXPECT_EQ(f2.get(), 2);
    EXPECT_EQ(f3.get(), 3);
}

TEST(MutexThreadPool, TaskCountersAreAccurate) {
    MutexThreadPool pool(4);

    std::vector<std::future<void>> futures;
    for (int i = 0; i < 50; ++i) {
        futures.push_back(pool.submit([] {}));
    }
    for (auto& f : futures) f.get();

    EXPECT_EQ(pool.tasks_submitted(), 50u);
    EXPECT_EQ(pool.tasks_completed(), 50u);
}

TEST(MutexThreadPool, WaitAllDrainsQueue) {
    MutexThreadPool pool(4);

    std::atomic<int> counter{0};
    for (int i = 0; i < 100; ++i) {
        pool.submit_detached([&counter] {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.wait_all();

    // After wait_all, all previously submitted tasks should be done
    EXPECT_EQ(counter.load(), 100);
}
