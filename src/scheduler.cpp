/**
 * @file scheduler.cpp
 * @brief Scheduler constructor, destructor, enqueue_timed(), and scheduler_loop().
 */

#include "scheduler.hpp"

namespace tpool {

Scheduler::Scheduler(std::size_t thread_count)
    : pool_{thread_count}
    , sched_thread_([this] { scheduler_loop(); })
{}

Scheduler::~Scheduler() {
    {
        std::unique_lock lock{mutex_};
        stop_ = true;
    }
    cv_.notify_all();
    if (sched_thread_.joinable()) sched_thread_.join();
}

void Scheduler::enqueue_timed(Item item) {
    {
        std::unique_lock lock{mutex_};
        heap_.push(std::move(item));
    }
    cv_.notify_one();
}

void Scheduler::scheduler_loop() {
    while (true) {
        std::unique_lock lock{mutex_};

        if (stop_) break;

        if (heap_.empty()) {
            cv_.wait(lock, [this] { return stop_ || !heap_.empty(); });
            if (stop_) break;
        }

        const TimePoint next_wake = heap_.top().when;
        const TimePoint now       = Clock::now();

        if (next_wake > now) {
            cv_.wait_until(lock, next_wake, [this, next_wake] {
                return stop_ ||
                       (!heap_.empty() && heap_.top().when < next_wake);
            });
            if (stop_) break;
            continue;
        }

        // Drain all ready items.
        while (!heap_.empty() && heap_.top().when <= Clock::now()) {
            Item item = heap_.top();
            heap_.pop();
            lock.unlock();
            item.dispatch();
            lock.lock();
        }
    }
}

} // namespace tpool
