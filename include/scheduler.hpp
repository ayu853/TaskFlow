#pragma once

#include "thread_pool.hpp"
#include "future_wrapper.hpp"

#include <chrono>
#include <functional>
#include <future>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <vector>
#include <thread>
#include <memory>
#include <concepts>
#include <type_traits>

/**
 * @file scheduler.hpp
 * @brief Time-based and priority-based task scheduler built on ThreadPool.
 *
 * The Scheduler owns a single background thread that wakes up at the
 * earliest scheduled time using condition_variable::wait_until, then
 * submits ready tasks to an embedded ThreadPool.
 *
 * Priority tasks bypass the time-heap and go directly to the pool's
 * internal priority queue, ensuring correct ordering without race conditions.
 */

namespace tpool {

/**
 * @brief Combined time + priority scheduler.
 */
class Scheduler {
public:
    using Clock      = std::chrono::steady_clock;
    using TimePoint  = Clock::time_point;
    using Duration   = Clock::duration;

    /**
     * @brief Construct a Scheduler.
     * @param thread_count  Number of worker threads in the underlying pool.
     */
    explicit Scheduler(std::size_t thread_count =
                           std::thread::hardware_concurrency());

    Scheduler(const Scheduler&)            = delete;
    Scheduler& operator=(const Scheduler&) = delete;
    Scheduler(Scheduler&&)                 = delete;
    Scheduler& operator=(Scheduler&&)      = delete;

    /**
     * @brief Destructor: stops the scheduler thread cleanly.
     */
    ~Scheduler();

    /**
     * @brief Submit a task to run after a relative delay.
     * @param delay  Minimum delay before execution.
     * @param fn     Callable to invoke (no arguments).
     * @return       FutureWrapper for the callable's result.
     */
    template <typename Rep, typename Period, typename Fn>
        requires std::invocable<Fn>
    auto submit_after(std::chrono::duration<Rep, Period> delay, Fn&& fn)
        -> FutureWrapper<std::invoke_result_t<Fn>>;

    /**
     * @brief Submit a task to run at an absolute time point.
     *
     * If the time point is in the past, the task is dispatched immediately.
     */
    template <typename Fn>
        requires std::invocable<Fn>
    auto submit_at(TimePoint when, Fn&& fn)
        -> FutureWrapper<std::invoke_result_t<Fn>>;

    /**
     * @brief Submit a task with an explicit priority (runs as soon as possible).
     *
     * Delegates directly to the pool's priority queue — ordering among
     * same-priority tasks submitted before the worker is free is guaranteed.
     */
    template <typename Fn>
        requires std::invocable<Fn>
    auto submit_priority(Priority prio, Fn&& fn)
        -> FutureWrapper<std::invoke_result_t<Fn>>;

    /**
     * @brief Returns the number of worker threads in the underlying pool.
     */
    [[nodiscard]] std::size_t thread_count() const noexcept {
        return pool_.thread_count();
    }

private:
    struct Item {
        TimePoint                   when;
        std::function<void()>       dispatch;

        bool operator>(const Item& o) const noexcept {
            return when > o.when; // min-heap by time
        }
    };

    using Heap = std::priority_queue<Item, std::vector<Item>, std::greater<Item>>;

    void enqueue_timed(Item item);
    void scheduler_loop();

    ThreadPool  pool_;
    Heap        heap_;
    std::mutex  mutex_;
    std::condition_variable cv_;
    bool        stop_{false};
    std::thread sched_thread_;
};

// ---- Template implementations ----

template <typename Rep, typename Period, typename Fn>
    requires std::invocable<Fn>
auto Scheduler::submit_after(std::chrono::duration<Rep, Period> delay, Fn&& fn)
    -> FutureWrapper<std::invoke_result_t<Fn>>
{
    return submit_at(Clock::now() + delay, std::forward<Fn>(fn));
}

template <typename Fn>
    requires std::invocable<Fn>
auto Scheduler::submit_at(TimePoint when, Fn&& fn)
    -> FutureWrapper<std::invoke_result_t<Fn>>
{
    using R = std::invoke_result_t<Fn>;

    auto task = std::make_shared<std::packaged_task<R()>>(std::forward<Fn>(fn));
    auto fut  = task->get_future();

    enqueue_timed(Item{
        .when     = when,
        .dispatch = [task = std::move(task), this]() mutable {
            pool_.submit([task = std::move(task)]() mutable { (*task)(); });
        }
    });

    return FutureWrapper<R>{std::move(fut)};
}

template <typename Fn>
    requires std::invocable<Fn>
auto Scheduler::submit_priority(Priority prio, Fn&& fn)
    -> FutureWrapper<std::invoke_result_t<Fn>>
{
    // Bypass the time-heap entirely — go straight to the pool's priority queue.
    return pool_.submit_with_priority(prio, std::forward<Fn>(fn));
}

} // namespace tpool
