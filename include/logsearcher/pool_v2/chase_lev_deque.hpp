#pragma once

///        This is the canonical data structure behind Go's goroutine scheduler,
///        Java's ForkJoinPool, and Rust's Tokio runtime.
///
///        Design:
///          - The OWNER thread pushes and pops from the BOTTOM (LIFO — cache-hot).
///          - THIEF threads steal from the TOP (FIFO — oldest tasks).
///          - No mutexes anywhere. All synchronization via atomics + CAS.
///
///        Memory ordering:
///          - bottom_ is only written by the owner → relaxed stores are safe.
///          - top_ is contested between owner (pop) and thieves (steal) → CAS.
///          - A seq_cst fence between bottom_ and top_ prevents the ABA problem
///            where both owner and thief think they grabbed the last item.
///
///        Reference: "Dynamic Circular Work-Stealing Deque"
///                   David Chase and Yossi Lev, SPAA 2005.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace logsearcher::v2 {

/// Lock-free work-stealing deque with a growable circular buffer.
///
/// @tparam T  The element type (typically a task pointer or small struct).
///            Must be trivially copyable for atomic load/store.
template<typename T>
class ChaseLevDeque {
public:
    /// Initial capacity (must be power of 2).
    static constexpr int64_t INITIAL_CAPACITY = 1024;

    ChaseLevDeque()
        : bottom_(0)
        , top_(0)
        , array_(new CircularArray(INITIAL_CAPACITY))
    {}

    ~ChaseLevDeque() {
        // Clean up the current array (leaked grow() arrays are handled
        // by garbage_ vector).
        delete array_.load(std::memory_order_relaxed);
        for (auto* arr : garbage_) {
            delete arr;
        }
    }

    // Non-copyable, non-movable
    ChaseLevDeque(const ChaseLevDeque&) = delete;
    ChaseLevDeque& operator=(const ChaseLevDeque&) = delete;

    // ── OWNER OPERATIONS (called by the owning thread only) ──────────────

    /// Push a task onto the bottom of the deque.
    /// Only the owner thread may call this. Lock-free, wait-free.
    void push(T item) {
        int64_t b = bottom_.load(std::memory_order_relaxed);
        int64_t t = top_.load(std::memory_order_acquire);
        CircularArray* arr = array_.load(std::memory_order_relaxed);

        if (b - t >= arr->capacity()) {
            // Deque is full — grow the circular buffer
            arr = arr->grow(b, t);
            // Keep old array alive until destructor (thieves may still read it)
            garbage_.push_back(array_.load(std::memory_order_relaxed));
            array_.store(arr, std::memory_order_relaxed);
        }

        arr->put(b, item);
        // Release fence: ensure the item is visible before we publish
        // the new bottom. Thieves read bottom_ with acquire.
        std::atomic_thread_fence(std::memory_order_release);
        bottom_.store(b + 1, std::memory_order_relaxed);
    }

    /// Pop a task from the bottom of the deque.
    /// Only the owner thread may call this.
    /// Returns the task, or a default-constructed T if the deque is empty.
    T pop() {
        int64_t b = bottom_.load(std::memory_order_relaxed) - 1;
        CircularArray* arr = array_.load(std::memory_order_relaxed);
        bottom_.store(b, std::memory_order_relaxed);

        // This seq_cst fence is CRITICAL.
        // It creates a total order between the owner's decrement of bottom_
        // and the thief's increment of top_. Without it, both could think
        // they successfully grabbed the last item (ABA problem).
        std::atomic_thread_fence(std::memory_order_seq_cst);

        int64_t t = top_.load(std::memory_order_relaxed);

        if (t <= b) {
            // Non-empty
            T item = arr->get(b);
            if (t == b) {
                // Last element — race with potential thieves.
                // Use CAS to arbitrate: only one of us gets it.
                if (!top_.compare_exchange_strong(
                        t, t + 1,
                        std::memory_order_seq_cst,
                        std::memory_order_relaxed)) {
                    // A thief beat us — deque is now empty
                    bottom_.store(b + 1, std::memory_order_relaxed);
                    return T{};
                }
                bottom_.store(b + 1, std::memory_order_relaxed);
            }
            return item;
        } else {
            // Deque was already empty
            bottom_.store(b + 1, std::memory_order_relaxed);
            return T{};
        }
    }

    /// Steal a task from the top of the deque.
    /// Any thread may call this (including the owner, though it's unusual).
    /// Returns the task, or a default-constructed T if steal failed.
    T steal() {
        int64_t t = top_.load(std::memory_order_acquire);
        // seq_cst fence: synchronize with owner's pop() fence
        std::atomic_thread_fence(std::memory_order_seq_cst);
        int64_t b = bottom_.load(std::memory_order_acquire);

        if (t < b) {
            // Non-empty — try to steal from the top
            CircularArray* arr = array_.load(std::memory_order_relaxed);
            T item = arr->get(t);

            // CAS to claim the item. If another thief beat us, we fail
            // gracefully and return empty.
            if (!top_.compare_exchange_strong(
                    t, t + 1,
                    std::memory_order_seq_cst,
                    std::memory_order_relaxed)) {
                return T{};  // Lost the race
            }
            return item;
        }
        return T{};  // Empty
    }

    /// Approximate size of the deque (for debugging/metrics).
    [[nodiscard]] int64_t size_approx() const {
        int64_t b = bottom_.load(std::memory_order_relaxed);
        int64_t t = top_.load(std::memory_order_relaxed);
        return b - t;
    }

    /// Whether the deque appears empty (approximate).
    [[nodiscard]] bool empty() const {
        return size_approx() <= 0;
    }

private:
    /// Growable circular buffer (power-of-2 sized) for the deque.
    /// Uses modular indexing: index i maps to buffer[i & (capacity - 1)].
    class CircularArray {
    public:
        explicit CircularArray(int64_t cap)
            : capacity_(cap)
            , mask_(cap - 1)
            , buffer_(static_cast<size_t>(cap))
        {}

        [[nodiscard]] int64_t capacity() const { return capacity_; }

        T get(int64_t index) const {
            return buffer_[static_cast<size_t>(index & mask_)]
                .load(std::memory_order_relaxed);
        }

        void put(int64_t index, T item) {
            buffer_[static_cast<size_t>(index & mask_)]
                .store(item, std::memory_order_relaxed);
        }

        /// Grow the buffer by 2x, copying existing elements.
        /// Called by the owner only (single-threaded context).
        CircularArray* grow(int64_t bottom, int64_t top) {
            auto* new_arr = new CircularArray(capacity_ * 2);
            for (int64_t i = top; i < bottom; ++i) {
                new_arr->put(i, get(i));
            }
            return new_arr;
        }

    private:
        int64_t                       capacity_;
        int64_t                       mask_;
        std::vector<std::atomic<T>>   buffer_;
    };

    // Cache-line aligned to prevent false sharing between
    // the owner (writing bottom_) and thieves (writing top_).
    alignas(64) std::atomic<int64_t>    bottom_;
    alignas(64) std::atomic<int64_t>    top_;
    alignas(64) std::atomic<CircularArray*>         array_;
    std::vector<CircularArray*>         garbage_;

    // Old arrays kept alive for safe memory reclamation.
    // Thieves may still be reading from a previous array when we grow.
    // A production system would use epoch-based reclamation; for our
    // benchmark purposes, deferring cleanup to the destructor is safe.
};

} // namespace logsearcher::v2
