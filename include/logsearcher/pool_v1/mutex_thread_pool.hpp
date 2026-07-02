#pragma once

#include "logsearcher/pool_v1/task_queue.hpp"
#include <atomic>
#include <cstddef>
#include <future>
#include <thread>
#include <type_traits>
#include <vector>

namespace logsearcher::v1
{

    class MutexThreadPool
    {
    public:
        explicit MutexThreadPool(
            size_t num_threads = std::thread::hardware_concurrency())
            : num_threads_(num_threads > 0 ? num_threads : 1)
        {
            workers_.reserve(num_threads_);
            for (size_t i = 0; i < num_threads_; ++i)
            {
                workers_.emplace_back([this, i]
                                      { worker_loop(i); });
            }
        }

        // Non-copyable, non-movable
        MutexThreadPool(const MutexThreadPool &) = delete;
        MutexThreadPool &operator=(const MutexThreadPool &) = delete;

        /// Submit a callable and receive a future for its result.
        template <typename F>
        auto submit(F &&func) -> std::future<std::invoke_result_t<F>>
        {
            using ReturnType = std::invoke_result_t<F>;

            auto promise = std::make_shared<std::promise<ReturnType>>();
            std::future<ReturnType> future = promise->get_future();

            queue_.push([p = std::move(promise),
                         f = std::forward<F>(func)]() mutable
                        {
            try {
                if constexpr (std::is_void_v<ReturnType>) {
                    f();
                    p->set_value();
                } else {
                    p->set_value(f());
                }
            } catch (...) {
                p->set_exception(std::current_exception());
            } });

            tasks_submitted_.fetch_add(1, std::memory_order_relaxed);
            return future;
        }

        /// Submit a task without caring about the result (fire-and-forget).
        void submit_detached(Task task)
        {
            queue_.push(std::move(task));
            tasks_submitted_.fetch_add(1, std::memory_order_relaxed);
        }

        /// Block until all submitted tasks have completed.
        /// Works by submitting N "poison pill" tasks and waiting for all workers
        /// to acknowledge them.
        void wait_all()
        {
            // Submit a barrier: one latch task per worker
            std::vector<std::future<void>> barriers;
            barriers.reserve(num_threads_);
            for (size_t i = 0; i < num_threads_; ++i)
            {
                barriers.push_back(submit([] {}));
            }
            for (auto &f : barriers)
            {
                f.get();
            }
        }

        /// Graceful shutdown: signal the queue and join all workers.
        ~MutexThreadPool()
        {
            queue_.shutdown();
            for (auto &worker : workers_)
            {
                if (worker.joinable())
                {
                    worker.join();
                }
            }
        }

        /// Number of worker threads.
        [[nodiscard]] size_t num_threads() const noexcept { return num_threads_; }

        /// Total tasks submitted (for benchmarking).
        [[nodiscard]] size_t tasks_submitted() const noexcept
        {
            return tasks_submitted_.load(std::memory_order_relaxed);
        }

        /// Total tasks completed (for benchmarking).
        [[nodiscard]] size_t tasks_completed() const noexcept
        {
            return tasks_completed_.load(std::memory_order_relaxed);
        }

    private:
        void worker_loop([[maybe_unused]] size_t worker_id)
        {
            while (true)
            {
                auto task = queue_.pop();
                if (!task.has_value())
                {
                    break; // Queue was shut down
                }
                (*task)();
                tasks_completed_.fetch_add(1, std::memory_order_relaxed);
            }
        }

        TaskQueue queue_;
        std::vector<std::thread> workers_;
        size_t num_threads_;
        std::atomic<size_t> tasks_submitted_{0};
        std::atomic<size_t> tasks_completed_{0};
    };

} 