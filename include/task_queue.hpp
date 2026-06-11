#pragma once

#include <queue>
#include <mutex>
#include <condition_variable>
#include <optional>
#include <concepts>
#include <cstddef>

/**
 * @file task_queue.hpp
 * @brief Thread-safe FIFO queue for task scheduling.
 *
 * Uses std::mutex + std::condition_variable to allow multiple producer
 * threads to push tasks and multiple consumer threads to pop them,
 * with no busy-waiting anywhere.
 */

namespace tpool {

/**
 * @brief Thread-safe unbounded FIFO queue.
 *
 * @tparam T The type of elements stored. Must be movable.
 *
 * Shutdown semantics: once shutdown() is called, all blocking pop()
 * calls return std::nullopt and subsequent push() calls are silently
 * dropped.  The queue can therefore be used as a clean termination
 * signal between producers and consumers.
 */
template <typename T>
    requires std::movable<T>
class TaskQueue {
public:
    TaskQueue() = default;

    // Non-copyable, non-movable (owns a mutex)
    TaskQueue(const TaskQueue&)            = delete;
    TaskQueue& operator=(const TaskQueue&) = delete;
    TaskQueue(TaskQueue&&)                 = delete;
    TaskQueue& operator=(TaskQueue&&)      = delete;

    ~TaskQueue() { shutdown(); }

    /**
     * @brief Push an item onto the back of the queue.
     *
     * After shutdown() has been called this is a no-op.
     *
     * @param item  Item to enqueue (moved in).
     */
    void push(T item) {
        {
            std::unique_lock lock{mutex_};
            if (shutdown_) return;
            queue_.push(std::move(item));
        }
        cv_.notify_one();
    }

    /**
     * @brief Block until an item is available, then pop and return it.
     *
     * Returns std::nullopt if the queue has been shut down and is empty.
     *
     * @return The front item, or std::nullopt on shutdown.
     */
    [[nodiscard]] std::optional<T> pop() {
        std::unique_lock lock{mutex_};
        cv_.wait(lock, [this] { return !queue_.empty() || shutdown_; });
        if (queue_.empty()) return std::nullopt;
        T item = std::move(queue_.front());
        queue_.pop();
        return item;
    }

    /**
     * @brief Non-blocking pop attempt.
     *
     * @return The front item if available, std::nullopt otherwise.
     */
    [[nodiscard]] std::optional<T> try_pop() {
        std::unique_lock lock{mutex_};
        if (queue_.empty()) return std::nullopt;
        T item = std::move(queue_.front());
        queue_.pop();
        return item;
    }

    /**
     * @brief Returns true if the queue currently holds no items.
     *
     * Note: the result may be stale by the time the caller uses it.
     */
    [[nodiscard]] bool empty() const noexcept {
        std::unique_lock lock{mutex_};
        return queue_.empty();
    }

    /**
     * @brief Returns the number of items currently in the queue.
     *
     * Note: the result may be stale by the time the caller uses it.
     */
    [[nodiscard]] std::size_t size() const noexcept {
        std::unique_lock lock{mutex_};
        return queue_.size();
    }

    /**
     * @brief Signal all waiting threads to wake up and exit.
     *
     * After this call push() becomes a no-op and pop() returns
     * std::nullopt once the queue drains.
     */
    void shutdown() noexcept {
        {
            std::unique_lock lock{mutex_};
            shutdown_ = true;
        }
        cv_.notify_all();
    }

    /**
     * @brief Returns true if shutdown() has been called.
     */
    [[nodiscard]] bool is_shutdown() const noexcept {
        std::unique_lock lock{mutex_};
        return shutdown_;
    }

private:
    mutable std::mutex      mutex_;
    std::condition_variable cv_;
    std::queue<T>           queue_;
    bool                    shutdown_{false};
};

} // namespace tpool
