#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>

namespace logsearcher::v1
{

    // To support both function, function pointer and the functor
    // Point to be noted, function does not accept any parameter, for that you can basically wrap the function inside the lambda taking no parameter
    using Task = std::function<void()>;

    class TaskQueue
    {
    public:
        TaskQueue() = default;

        // Non-copyable, non-movable (owns synchronization primitives)
        TaskQueue(const TaskQueue &) = delete;
        TaskQueue &operator=(const TaskQueue &) = delete;

        /// Enqueue a task. Wakes one waiting worker.
        void push(Task task)
        {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                queue_.push_back(std::move(task));
            }
            cv_.notify_one();
        }

        // Dequeue a task. Blocks until a task is available or the queue is stopped.
        [[nodiscard]] std::optional<Task> pop()
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]
                     { return !queue_.empty() || stopped_; });

            if (stopped_ && queue_.empty())
            {
                return std::nullopt;
            }

            Task task = std::move(queue_.front());
            queue_.pop_front();
            return task;
        }

        // Try to dequeue without blocking Used by the benchmark harness to measure queue depth.
        [[nodiscard]] std::optional<Task> try_pop()
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (queue_.empty())
            {
                return std::nullopt;
            }
            Task task = std::move(queue_.front());
            queue_.pop_front();
            return task;
        }

        // Signal all workers to stop. Workers will drain remaining tasks and then exit.
        void shutdown()
        {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                stopped_ = true;
            }
            cv_.notify_all();
        }

        // Current number of pending tasks
        [[nodiscard]] size_t size_approx() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return queue_.size();
        }

        /// Whether shutdown has been called.
        [[nodiscard]] bool is_stopped() const
        {
            std::lock_guard<std::mutex> lock(mutex_);
            return stopped_;
        }

    private:
        std::deque<Task> queue_;
        mutable std::mutex mutex_;
        std::condition_variable cv_;
        bool stopped_ = false;
    };

}