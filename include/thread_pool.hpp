#pragma once

#include "task_queue.hpp"
#include "future_wrapper.hpp"

#include <thread>
#include <vector>
#include <functional>
#include <future>
#include <memory>
#include <concepts>
#include <type_traits>
#include <mutex>
#include <condition_variable>
#include <queue>

/**
 * @file thread_pool.hpp
 * @brief Fixed-size thread pool with std::future-returning submit().
 *
 * Design decisions:
 *  - Fixed thread count: avoids the complexity of dynamic scaling while
 *    delivering predictable latency on CPU-bound work.
 *  - packaged_task: automatically wires the callable return value (or
 *    exception) to the associated std::future, simpler and safer than
 *    managing a raw std::promise.
 *  - condition_variable over busy-wait: workers sleep at zero CPU cost
 *    when the queue is empty.
 *  - RAII shutdown: the destructor sets a stop flag, drains the queue,
 *    and joins every worker — no detach(), no leaked threads.
 *  - Priority queue: a secondary std::priority_queue allows HIGH/NORMAL/LOW
 *    prioritisation; workers drain the priority queue before the FIFO queue.
 */

namespace tpool {

/**
 * @brief Task priority levels used by submit_with_priority().
 */
enum class Priority : int {
    LOW    = 0,
    NORMAL = 1,
    HIGH   = 2,
};

/**
 * @brief A thread pool that executes submitted tasks on a fixed set of worker threads.
 *
 * Usage:
 * @code
 *   tpool::ThreadPool pool{4};
 *   auto fw = pool.submit([] { return 42; });
 *   int result = fw.get(); // == 42
 * @endcode
 */
class ThreadPool {
public:
    /**
     * @brief Construct a thread pool.
     * @param thread_count  Number of worker threads.  Defaults to the
     *                      hardware concurrency reported by the OS.
     */
    explicit ThreadPool(std::size_t thread_count =
                            std::thread::hardware_concurrency());

    /// Non-copyable, non-movable.
    ThreadPool(const ThreadPool&)            = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&)                 = delete;
    ThreadPool& operator=(ThreadPool&&)      = delete;

    /**
     * @brief Destructor: stops accepting new tasks, drains the queue,
     *        and joins all worker threads.
     */
    ~ThreadPool();

    /**
     * @brief Submit a callable with arguments for execution (FIFO order).
     *
     * @tparam Fn   Any callable type.
     * @tparam Args Argument types forwarded to Fn.
     * @param fn    The callable.
     * @param args  Arguments.
     * @return      FutureWrapper<return-type-of-Fn(Args...)>.
     */
    template <typename Fn, typename... Args>
        requires std::invocable<Fn, Args...>
    auto submit(Fn&& fn, Args&&... args)
        -> FutureWrapper<std::invoke_result_t<Fn, Args...>>;

    /**
     * @brief Submit a callable with an explicit priority.
     *
     * HIGH-priority tasks are dequeued before NORMAL/LOW tasks.
     * Among tasks with the same priority, order is unspecified.
     *
     * @param prio  Priority::HIGH, NORMAL, or LOW.
     * @param fn    Callable (no extra arguments — bind them beforehand).
     * @return      FutureWrapper<return-type-of-Fn>.
     */
    template <typename Fn>
        requires std::invocable<Fn>
    auto submit_with_priority(Priority prio, Fn&& fn)
        -> FutureWrapper<std::invoke_result_t<Fn>>;

    /**
     * @brief Returns the number of worker threads in the pool.
     */
    [[nodiscard]] std::size_t thread_count() const noexcept {
        return workers_.size();
    }

private:
    // ---- Priority-aware work item ----
    struct PriTask {
        int                      prio; // higher = runs sooner
        std::function<void()>    fn;

        bool operator<(const PriTask& o) const noexcept {
            return prio < o.prio; // max-heap: higher prio on top
        }
    };

    // ---- Worker internals ----
    mutable std::mutex      mutex_;
    std::condition_variable cv_;
    bool                    stop_{false};

    /// FIFO queue for normal submit().
    std::queue<std::function<void()>>      fifo_queue_;

    /// Priority queue for submit_with_priority().
    std::priority_queue<PriTask>           prio_queue_;

    /// Worker threads.
    std::vector<std::thread> workers_;

    /// Internal push for FIFO tasks.
    void push_fifo(std::function<void()> fn);

    /// Internal push for priority tasks.
    void push_priority(int prio, std::function<void()> fn);

    /// The worker loop executed by each thread.
    void worker_loop();
};

// ---- Template implementations ----

template <typename Fn, typename... Args>
    requires std::invocable<Fn, Args...>
auto ThreadPool::submit(Fn&& fn, Args&&... args)
    -> FutureWrapper<std::invoke_result_t<Fn, Args...>>
{
    using R = std::invoke_result_t<Fn, Args...>;

    auto bound = [f  = std::forward<Fn>(fn),
                  ... a = std::forward<Args>(args)]() mutable -> R {
        return std::invoke(std::move(f), std::move(a)...);
    };

    auto task = std::make_shared<std::packaged_task<R()>>(std::move(bound));
    auto fut  = task->get_future();

    push_fifo([task = std::move(task)]() mutable { (*task)(); });

    return FutureWrapper<R>{std::move(fut)};
}

template <typename Fn>
    requires std::invocable<Fn>
auto ThreadPool::submit_with_priority(Priority prio, Fn&& fn)
    -> FutureWrapper<std::invoke_result_t<Fn>>
{
    using R = std::invoke_result_t<Fn>;

    auto task = std::make_shared<std::packaged_task<R()>>(std::forward<Fn>(fn));
    auto fut  = task->get_future();

    push_priority(static_cast<int>(prio),
                  [task = std::move(task)]() mutable { (*task)(); });

    return FutureWrapper<R>{std::move(fut)};
}

// ---- FutureWrapper<T>::then() implementation (needs ThreadPool complete) ----

template <typename T>
template <typename Fn>
    requires std::invocable<Fn, T>
auto FutureWrapper<T>::then(Fn&& fn, ThreadPool& pool)
    -> FutureWrapper<std::invoke_result_t<Fn, T>>
{
    using R = std::invoke_result_t<Fn, T>;

    auto shared_fut = std::make_shared<std::future<T>>(std::move(future_));
    auto shared_fn  = std::make_shared<std::decay_t<Fn>>(std::forward<Fn>(fn));

    auto bridge_promise = std::make_shared<std::promise<R>>();
    auto bridge_future  = bridge_promise->get_future();

    std::thread([shared_fut  = std::move(shared_fut),
                 shared_fn   = std::move(shared_fn),
                 bp          = std::move(bridge_promise),
                 &pool]() mutable {
        try {
            T val = shared_fut->get();
            auto fw = pool.submit([fn = std::move(shared_fn), v = std::move(val)]() mutable -> R {
                return (*fn)(std::move(v));
            });
            try {
                if constexpr (std::is_void_v<R>) {
                    fw.get();
                    bp->set_value();
                } else {
                    bp->set_value(fw.get());
                }
            } catch (...) {
                bp->set_exception(std::current_exception());
            }
        } catch (...) {
            bp->set_exception(std::current_exception());
        }
    }).detach();

    return FutureWrapper<R>{std::move(bridge_future)};
}

// void specialisation of then()
template <typename Fn>
    requires std::invocable<Fn>
auto FutureWrapper<void>::then(Fn&& fn, ThreadPool& pool)
    -> FutureWrapper<std::invoke_result_t<Fn>>
{
    using R = std::invoke_result_t<Fn>;

    auto shared_fut = std::make_shared<std::future<void>>(std::move(future_));
    auto shared_fn  = std::make_shared<std::decay_t<Fn>>(std::forward<Fn>(fn));

    auto bridge_promise = std::make_shared<std::promise<R>>();
    auto bridge_future  = bridge_promise->get_future();

    std::thread([shared_fut = std::move(shared_fut),
                 shared_fn  = std::move(shared_fn),
                 bp         = std::move(bridge_promise),
                 &pool]() mutable {
        try {
            shared_fut->get();
            auto fw = pool.submit([fn = std::move(shared_fn)]() mutable -> R {
                return (*fn)();
            });
            try {
                if constexpr (std::is_void_v<R>) {
                    fw.get();
                    bp->set_value();
                } else {
                    bp->set_value(fw.get());
                }
            } catch (...) {
                bp->set_exception(std::current_exception());
            }
        } catch (...) {
            bp->set_exception(std::current_exception());
        }
    }).detach();

    return FutureWrapper<R>{std::move(bridge_future)};
}

} // namespace tpool
