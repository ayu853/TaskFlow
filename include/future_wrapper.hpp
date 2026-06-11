#pragma once

#include <future>
#include <chrono>
#include <functional>
#include <type_traits>
#include <concepts>

/**
 * @file future_wrapper.hpp
 * @brief Thin RAII wrapper around std::future with .then() chaining support.
 */

namespace tpool {

// Forward declaration — FutureWrapper<T>::then() needs to submit work to a pool.
class ThreadPool;

/**
 * @brief RAII wrapper around std::future<T>.
 *
 * Adds:
 *  - is_ready() — non-blocking check via wait_for(0s)
 *  - then(fn, pool) — chain: when *this* resolves, submit fn(result) to pool
 *
 * @tparam T  The value type produced by the wrapped future.
 */
template <typename T>
class FutureWrapper {
public:
    explicit FutureWrapper(std::future<T> f) : future_(std::move(f)) {}

    FutureWrapper(FutureWrapper&&) noexcept            = default;
    FutureWrapper& operator=(FutureWrapper&&) noexcept = default;

    FutureWrapper(const FutureWrapper&)            = delete;
    FutureWrapper& operator=(const FutureWrapper&) = delete;

    /**
     * @brief Block until the result is available and return it.
     */
    T get() { return future_.get(); }

    /**
     * @brief Non-blocking readiness check.
     * @return true if the result is already available.
     */
    [[nodiscard]] bool is_ready() const {
        if (!future_.valid()) return true;
        return future_.wait_for(std::chrono::seconds{0}) ==
               std::future_status::ready;
    }

    /**
     * @brief Chain a continuation onto this future.
     *
     * Spawns a std::thread that blocks on *this* future then submits
     * the continuation callable to @p pool.  Returns a new
     * FutureWrapper for the continuation's result.
     *
     * @tparam Fn   Callable accepting T (or void for FutureWrapper<void>).
     * @param fn    The continuation.
     * @param pool  The ThreadPool to submit the continuation into.
     * @return      FutureWrapper<return-type-of-Fn>.
     */
    template <typename Fn>
        requires std::invocable<Fn, T>
    auto then(Fn&& fn, ThreadPool& pool) -> FutureWrapper<std::invoke_result_t<Fn, T>>;

    /**
     * @brief Access the underlying std::future (e.g. to pass to std::async machinery).
     */
    std::future<T>& underlying() noexcept { return future_; }

private:
    std::future<T> future_;
};

// ---- Specialisation for void futures ----

template <>
class FutureWrapper<void> {
public:
    explicit FutureWrapper(std::future<void> f) : future_(std::move(f)) {}

    FutureWrapper(FutureWrapper&&) noexcept            = default;
    FutureWrapper& operator=(FutureWrapper&&) noexcept = default;

    FutureWrapper(const FutureWrapper&)            = delete;
    FutureWrapper& operator=(const FutureWrapper&) = delete;

    /** @brief Block until the task finishes. */
    void get() { future_.get(); }

    /** @brief Non-blocking readiness check. */
    [[nodiscard]] bool is_ready() const {
        if (!future_.valid()) return true;
        return future_.wait_for(std::chrono::seconds{0}) ==
               std::future_status::ready;
    }

    /**
     * @brief Chain a continuation onto a void future.
     */
    template <typename Fn>
        requires std::invocable<Fn>
    auto then(Fn&& fn, ThreadPool& pool) -> FutureWrapper<std::invoke_result_t<Fn>>;

    std::future<void>& underlying() noexcept { return future_; }

private:
    std::future<void> future_;
};

} // namespace tpool

// Include the implementation after ThreadPool is defined (see thread_pool.hpp)
// The .then() bodies are provided in thread_pool.hpp to break the circular dep.
