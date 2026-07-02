#pragma once

///        Key differences from V1 (MutexThreadPool):
///          - No centralized mutex. Each thread has its own deque.
///          - Owner pops from bottom (LIFO → cache-hot tasks).
///          - Idle threads steal from others' top (FIFO → oldest tasks).
///          - Synchronization is entirely via atomic CAS — no blocking.

#include "logsearcher/pool_v2/chase_lev_deque.hpp"

#include <atomic>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <random>
#include <thread>
#include <type_traits>
#include <vector>

#ifdef _MSC_VER
    #include <intrin.h>
#endif

namespace logsearcher::v2 {

using Task = std::function<void()>;

class WorkStealingPool {
public:
    /// Per-worker state, cache-line aligned to prevent false sharing.
    struct alignas(64) WorkerState {
        ChaseLevDeque<Task*>  deque;
        std::atomic<size_t>   tasks_executed{0};
        std::atomic<size_t>   steal_attempts{0};
        std::atomic<size_t>   steal_successes{0};
        
        std::mutex            inbox_mutex;
        std::vector<Task*>    inbox;
        alignas(64) std::atomic<bool> inbox_empty{true};
    };

    /// Create a work-stealing pool with the given number of workers.
    explicit WorkStealingPool(
        size_t num_threads = std::thread::hardware_concurrency())
        : num_threads_(num_threads > 0 ? num_threads : 1)
        , running_(true)
    {
        // Allocate worker states using unique_ptr because WorkerState
        // is non-copyable (ChaseLevDeque deletes copy ctor).
        workers_.reserve(num_threads_);
        for (size_t i = 0; i < num_threads_; ++i) {
            workers_.push_back(std::make_unique<WorkerState>());
        }

        // Spawn worker threads
        threads_.reserve(num_threads_);
        for (size_t i = 0; i < num_threads_; ++i) {
            threads_.emplace_back([this, i] {
                worker_loop(i);
            });
        }
    }

    // Non-copyable, non-movable
    WorkStealingPool(const WorkStealingPool&) = delete;
    WorkStealingPool& operator=(const WorkStealingPool&) = delete;

    /// Submit a callable and receive a future for its result.
    template<typename F>
    auto submit(F&& func) -> std::future<std::invoke_result_t<F>> {
        return submit_to(std::forward<F>(func), next_worker());
    }

    /// Submit to a specific worker's deque (for affinity-aware scheduling).
    template<typename F>
    auto submit_to(F&& func, size_t worker_hint)
        -> std::future<std::invoke_result_t<F>>
    {
        using ReturnType = std::invoke_result_t<F>;

        auto promise = std::make_shared<std::promise<ReturnType>>();
        std::future<ReturnType> future = promise->get_future();

        auto* task = new Task([p = std::move(promise),
                               f = std::forward<F>(func)]() mutable {
            try {
                if constexpr (std::is_void_v<ReturnType>) {
                    f();
                    p->set_value();
                } else {
                    p->set_value(f());
                }
            } catch (...) {
                p->set_exception(std::current_exception());
            }
        });

        size_t target = worker_hint % num_threads_;
        {
            std::lock_guard<std::mutex> lock(workers_[target]->inbox_mutex);
            workers_[target]->inbox.push_back(task);
            workers_[target]->inbox_empty.store(false, std::memory_order_release);
        }
        tasks_submitted_.fetch_add(1, std::memory_order_relaxed);

        return future;
    }

    /// Submit a task without caring about the result (fire-and-forget).
    void submit_detached(Task task) {
        auto* t = new Task(std::move(task));
        size_t target = next_worker();
        {
            std::lock_guard<std::mutex> lock(workers_[target]->inbox_mutex);
            workers_[target]->inbox.push_back(t);
            workers_[target]->inbox_empty.store(false, std::memory_order_release);
        }
        tasks_submitted_.fetch_add(1, std::memory_order_relaxed);
    }

    void wait_all() {
        while (total_tasks_executed() < tasks_submitted()) {
            std::this_thread::yield();
        }
    }

    /// Graceful shutdown.
    ~WorkStealingPool() {
        running_.store(false, std::memory_order_release);
        for (auto& t : threads_) {
            if (t.joinable()) {
                t.join();
            }
        }
    }

    // ── Metrics (for benchmarking) ──────────────────────────────────────

    [[nodiscard]] size_t num_threads() const noexcept { return num_threads_; }

    [[nodiscard]] size_t tasks_submitted() const noexcept {
        return tasks_submitted_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] size_t total_tasks_executed() const noexcept {
        size_t total = 0;
        for (size_t i = 0; i < num_threads_; ++i) {
            total += workers_[i]->tasks_executed.load(std::memory_order_relaxed);
        }
        return total;
    }

    [[nodiscard]] size_t total_steal_attempts() const noexcept {
        size_t total = 0;
        for (size_t i = 0; i < num_threads_; ++i) {
            total += workers_[i]->steal_attempts.load(std::memory_order_relaxed);
        }
        return total;
    }

    [[nodiscard]] size_t total_steal_successes() const noexcept {
        size_t total = 0;
        for (size_t i = 0; i < num_threads_; ++i) {
            total += workers_[i]->steal_successes.load(std::memory_order_relaxed);
        }
        return total;
    }

    /// Per-worker stats for detailed analysis.
    struct WorkerStats {
        size_t worker_id;
        size_t tasks_executed;
        size_t steal_attempts;
        size_t steal_successes;
    };

    [[nodiscard]] std::vector<WorkerStats> per_worker_stats() const {
        std::vector<WorkerStats> stats;
        stats.reserve(num_threads_);
        for (size_t i = 0; i < num_threads_; ++i) {
            stats.push_back({
                i,
                workers_[i]->tasks_executed.load(std::memory_order_relaxed),
                workers_[i]->steal_attempts.load(std::memory_order_relaxed),
                workers_[i]->steal_successes.load(std::memory_order_relaxed),
            });
        }
        return stats;
    }

private:
    void worker_loop(size_t id) {
        // Thread-local RNG for random victim selection.
        // Random starting point avoids thundering herd on one victim.
        std::mt19937 rng(static_cast<unsigned>(id * 2654435761u));

        unsigned spin_count = 0;
        constexpr unsigned MAX_SPINS = 64;

        while (running_.load(std::memory_order_acquire)) {
            // 0. Drain inbox into our deque (only owner pushes)
            if (!workers_[id]->inbox_empty.load(std::memory_order_acquire)) {
                std::lock_guard<std::mutex> lock(workers_[id]->inbox_mutex);
                for (Task* t : workers_[id]->inbox) {
                    workers_[id]->deque.push(t);
                }
                workers_[id]->inbox.clear();
                workers_[id]->inbox_empty.store(true, std::memory_order_release);
            }

            // 1. Try to pop from our own deque (LIFO — cache-hot)
            Task* task = workers_[id]->deque.pop();
            if (task != nullptr) {
                (*task)();
                delete task;
                workers_[id]->tasks_executed.fetch_add(1, std::memory_order_relaxed);
                spin_count = 0;
                continue;
            }

            // 2. Our deque is empty — attempt to steal
            bool stolen = false;
            size_t start = rng() % num_threads_;

            for (size_t k = 0; k < num_threads_; ++k) {
                size_t victim = (start + k) % num_threads_;
                if (victim == id) continue;

                workers_[id]->steal_attempts.fetch_add(1, std::memory_order_relaxed);

                Task* stolen_task = workers_[victim]->deque.steal();
                if (stolen_task != nullptr) {
                    (*stolen_task)();
                    delete stolen_task;
                    workers_[id]->tasks_executed.fetch_add(1, std::memory_order_relaxed);
                    workers_[id]->steal_successes.fetch_add(1, std::memory_order_relaxed);
                    stolen = true;
                    spin_count = 0;
                    break;
                }
            }

            // 3. Nothing to do — exponential backoff
            if (!stolen) {
                ++spin_count;
                if (spin_count < MAX_SPINS / 4) {
                    // Busy spin — stay hot
                    #ifdef _MSC_VER
                        _mm_pause();  // PAUSE instruction on x86
                    #else
                        __builtin_ia32_pause();
                    #endif
                } else if (spin_count < MAX_SPINS) {
                    // Yield to other threads
                    std::this_thread::yield();
                } else {
                    // Sleep briefly to avoid burning CPU
                    std::this_thread::sleep_for(
                        std::chrono::microseconds(50));
                }
            }
        }

        // Drain remaining tasks before exit
        if (!workers_[id]->inbox_empty.load(std::memory_order_acquire)) {
            std::lock_guard<std::mutex> lock(workers_[id]->inbox_mutex);
            for (Task* t : workers_[id]->inbox) {
                workers_[id]->deque.push(t);
            }
            workers_[id]->inbox.clear();
            workers_[id]->inbox_empty.store(true, std::memory_order_release);
        }

        while (true) {
            Task* task = workers_[id]->deque.pop();
            if (task == nullptr) break;
            (*task)();
            delete task;
            workers_[id]->tasks_executed.fetch_add(1, std::memory_order_relaxed);
        }
    }

    /// Round-robin worker selection for submitted tasks.
    size_t next_worker() {
        return submit_counter_.fetch_add(1, std::memory_order_relaxed) % num_threads_;
    }

    size_t                      num_threads_;
    std::atomic<bool>           running_;
    std::vector<std::unique_ptr<WorkerState>> workers_;
    std::vector<std::thread>    threads_;
    std::atomic<size_t>         tasks_submitted_{0};
    std::atomic<size_t>         submit_counter_{0};
};

} // namespace logsearcher::v2
