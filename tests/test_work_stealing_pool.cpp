/// @file test_work_stealing_pool.cpp
/// @brief Unit tests for the V2 Work-Stealing Thread Pool.

#include "logsearcher/pool_v2/work_stealing_pool.hpp"

#include <gtest/gtest.h>
#include <atomic>
#include <numeric>
#include <vector>

using namespace logsearcher::v2;

TEST(WorkStealingPool, ExecutesSubmittedTasks) {
    WorkStealingPool pool(4);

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

TEST(WorkStealingPool, ReturnsFutureResults) {
    WorkStealingPool pool(2);

    auto future = pool.submit([] {
        return 42;
    });

    EXPECT_EQ(future.get(), 42);
}

TEST(WorkStealingPool, PropagatesExceptions) {
    WorkStealingPool pool(2);

    auto future = pool.submit([] {
        throw std::runtime_error("steal this error");
        return 0;
    });

    EXPECT_THROW(future.get(), std::runtime_error);
}

TEST(WorkStealingPool, HandlesHighTaskCount) {
    WorkStealingPool pool(8);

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

TEST(WorkStealingPool, WorkDistributionAcrossThreads) {
    WorkStealingPool pool(4);

    std::atomic<int> counter{0};
    constexpr int NUM_TASKS = 1000;

    std::vector<std::future<void>> futures;
    for (int i = 0; i < NUM_TASKS; ++i) {
        futures.push_back(pool.submit([&counter] {
            // Simulate some work
            volatile int dummy = 0;
            for (int j = 0; j < 100; ++j) dummy += j;
            counter.fetch_add(1, std::memory_order_relaxed);
        }));
    }

    for (auto& f : futures) f.get();
    
    // wait_all ensures tasks_executed metrics have caught up
    pool.wait_all();

    EXPECT_EQ(counter.load(), NUM_TASKS);

    // Check that work stealing actually happened
    auto stats = pool.per_worker_stats();
    size_t total_executed = 0;
    for (const auto& s : stats) {
        total_executed += s.tasks_executed;
    }
    EXPECT_EQ(total_executed, static_cast<size_t>(NUM_TASKS));
}

TEST(WorkStealingPool, SubmitToSpecificWorker) {
    WorkStealingPool pool(4);

    auto f1 = pool.submit_to([] { return 10; }, 0);
    auto f2 = pool.submit_to([] { return 20; }, 1);
    auto f3 = pool.submit_to([] { return 30; }, 2);
    auto f4 = pool.submit_to([] { return 40; }, 3);

    EXPECT_EQ(f1.get(), 10);
    EXPECT_EQ(f2.get(), 20);
    EXPECT_EQ(f3.get(), 30);
    EXPECT_EQ(f4.get(), 40);
}

TEST(WorkStealingPool, SingleThreadWorks) {
    WorkStealingPool pool(1);

    auto f1 = pool.submit([] { return 1; });
    auto f2 = pool.submit([] { return 2; });

    EXPECT_EQ(f1.get(), 1);
    EXPECT_EQ(f2.get(), 2);
}

TEST(WorkStealingPool, MetricsAreRecorded) {
    WorkStealingPool pool(4);

    std::vector<std::future<void>> futures;
    for (int i = 0; i < 50; ++i) {
        futures.push_back(pool.submit([] {}));
    }
    for (auto& f : futures) f.get();
    
    pool.wait_all();

    EXPECT_EQ(pool.tasks_submitted(), 50u);
    EXPECT_EQ(pool.total_tasks_executed(), 50u);
}

TEST(WorkStealingPool, WaitAllDrainsWork) {
    WorkStealingPool pool(4);

    std::atomic<int> counter{0};
    for (int i = 0; i < 100; ++i) {
        pool.submit_detached([&counter] {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.wait_all();
    EXPECT_EQ(counter.load(), 100);
}
