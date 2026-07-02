/// @file test_chase_lev_deque.cpp
/// @brief Unit tests for the Chase-Lev work-stealing deque.

#include "logsearcher/pool_v2/chase_lev_deque.hpp"

#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <set>
#include <thread>
#include <vector>

using namespace logsearcher::v2;

TEST(ChaseLevDeque, PushAndPopSingleThread) {
    ChaseLevDeque<int> deque;

    deque.push(1);
    deque.push(2);
    deque.push(3);

    // Pop is LIFO (from bottom)
    EXPECT_EQ(deque.pop(), 3);
    EXPECT_EQ(deque.pop(), 2);
    EXPECT_EQ(deque.pop(), 1);
}

TEST(ChaseLevDeque, PopFromEmptyReturnsDefault) {
    ChaseLevDeque<int> deque;
    EXPECT_EQ(deque.pop(), 0);  // Default-constructed int
}

TEST(ChaseLevDeque, StealFromEmptyReturnsDefault) {
    ChaseLevDeque<int> deque;
    EXPECT_EQ(deque.steal(), 0);
}

TEST(ChaseLevDeque, StealIsFIFO) {
    ChaseLevDeque<int> deque;

    deque.push(10);
    deque.push(20);
    deque.push(30);

    // Steal is FIFO (from top)
    EXPECT_EQ(deque.steal(), 10);
    EXPECT_EQ(deque.steal(), 20);
    EXPECT_EQ(deque.steal(), 30);
}

TEST(ChaseLevDeque, MixedPushPopSteal) {
    ChaseLevDeque<int> deque;

    deque.push(1);
    deque.push(2);
    deque.push(3);

    EXPECT_EQ(deque.steal(), 1);  // Top
    EXPECT_EQ(deque.pop(), 3);    // Bottom

    deque.push(4);
    EXPECT_EQ(deque.pop(), 4);    // Bottom
    EXPECT_EQ(deque.pop(), 2);    // Only item left
}

TEST(ChaseLevDeque, SizeApprox) {
    ChaseLevDeque<int> deque;

    EXPECT_EQ(deque.size_approx(), 0);

    deque.push(1);
    deque.push(2);
    EXPECT_EQ(deque.size_approx(), 2);

    deque.pop();
    EXPECT_EQ(deque.size_approx(), 1);
}

TEST(ChaseLevDeque, GrowsBeyondInitialCapacity) {
    ChaseLevDeque<int> deque;

    // Push more items than the initial capacity (1024)
    constexpr int N = 2000;
    for (int i = 0; i < N; ++i) {
        deque.push(i);
    }

    EXPECT_EQ(deque.size_approx(), N);

    // Pop all and verify
    for (int i = N - 1; i >= 0; --i) {
        EXPECT_EQ(deque.pop(), i);
    }
}

TEST(ChaseLevDeque, ConcurrentStealFromMultipleThreads) {
    ChaseLevDeque<int> deque;

    constexpr int N = 10000;

    // Owner pushes all items
    for (int i = 1; i <= N; ++i) {
        deque.push(i);
    }

    // Multiple thieves steal concurrently
    constexpr int NUM_THIEVES = 4;
    std::vector<std::vector<int>> stolen(NUM_THIEVES);
    std::vector<std::thread> thieves;

    for (int t = 0; t < NUM_THIEVES; ++t) {
        thieves.emplace_back([&deque, &stolen, t] {
            while (true) {
                int item = deque.steal();
                if (item == 0) break;  // Empty or lost race
                stolen[t].push_back(item);
            }
        });
    }

    for (auto& th : thieves) {
        th.join();
    }

    // All stolen items should be unique and within [1, N]
    std::set<int> all_stolen;
    for (const auto& v : stolen) {
        for (int item : v) {
            EXPECT_GE(item, 1);
            EXPECT_LE(item, N);
            auto [_, inserted] = all_stolen.insert(item);
            EXPECT_TRUE(inserted) << "Duplicate stolen item: " << item;
        }
    }
}

TEST(ChaseLevDeque, OwnerAndThievesConcurrent) {
    ChaseLevDeque<int> deque;

    std::atomic<bool> done{false};
    std::atomic<int> owner_count{0};
    std::atomic<int> thief_count{0};

    constexpr int N = 5000;

    // Owner thread: push and pop
    std::thread owner([&] {
        for (int i = 1; i <= N; ++i) {
            deque.push(i);
            // Occasionally pop from own deque
            if (i % 3 == 0) {
                int item = deque.pop();
                if (item != 0) {
                    owner_count.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
        done.store(true, std::memory_order_release);
    });

    // Thief thread
    std::thread thief([&] {
        while (!done.load(std::memory_order_acquire) || !deque.empty()) {
            int item = deque.steal();
            if (item != 0) {
                thief_count.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });

    owner.join();
    thief.join();

    // Total processed should equal N (every pushed item is either popped or stolen)
    int total = owner_count.load() + thief_count.load();

    // The remaining items in the deque
    int remaining = 0;
    while (deque.pop() != 0) {
        ++remaining;
    }

    EXPECT_EQ(total + remaining, N);
}
