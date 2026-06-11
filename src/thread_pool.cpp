/**
 * @file thread_pool.cpp
 * @brief ThreadPool constructor, destructor, and worker loop.
 */

#include "thread_pool.hpp"

#include <stdexcept>

namespace tpool {

ThreadPool::ThreadPool(std::size_t thread_count) {
    if (thread_count == 0) thread_count = 1;

    workers_.reserve(thread_count);
    for (std::size_t i = 0; i < thread_count; ++i) {
        workers_.emplace_back([this] { worker_loop(); });
    }
}

ThreadPool::~ThreadPool() {
    {
        std::unique_lock lock{mutex_};
        stop_ = true;
    }
    cv_.notify_all();

    for (auto& t : workers_) {
        if (t.joinable()) t.join();
    }
}

void ThreadPool::push_fifo(std::function<void()> fn) {
    {
        std::unique_lock lock{mutex_};
        if (stop_) return;
        fifo_queue_.push(std::move(fn));
    }
    cv_.notify_one();
}

void ThreadPool::push_priority(int prio, std::function<void()> fn) {
    {
        std::unique_lock lock{mutex_};
        if (stop_) return;
        prio_queue_.push(PriTask{prio, std::move(fn)});
    }
    cv_.notify_one();
}

void ThreadPool::worker_loop() {
    while (true) {
        std::unique_lock lock{mutex_};
        cv_.wait(lock, [this] {
            return stop_ || !prio_queue_.empty() || !fifo_queue_.empty();
        });

        if (stop_ && prio_queue_.empty() && fifo_queue_.empty()) break;

        std::function<void()> task;

        // Priority queue takes precedence over FIFO queue.
        if (!prio_queue_.empty()) {
            task = std::move(const_cast<PriTask&>(prio_queue_.top()).fn);
            prio_queue_.pop();
        } else if (!fifo_queue_.empty()) {
            task = std::move(fifo_queue_.front());
            fifo_queue_.pop();
        } else {
            continue; // spurious wakeup
        }

        lock.unlock();
        task();
    }
}

} // namespace tpool
