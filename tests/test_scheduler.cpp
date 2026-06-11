#include "scheduler.hpp"
#include "thread_pool.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <vector>
#include <thread>
#include <mutex>

using namespace tpool;
using namespace std::chrono_literals;
using Clock = Scheduler::Clock;

// ---- submit_after fires after at least the requested delay ----
TEST(SchedulerTest, SubmitAfterDelay) {
    Scheduler sched{2};
    auto start = Clock::now();

    auto fw = sched.submit_after(100ms, [] { return Clock::now(); });
    auto fired_at = fw.get();

    auto elapsed = fired_at - start;
    EXPECT_GE(elapsed, 90ms);
}

// ---- submit_at with past time_point fires immediately ----
TEST(SchedulerTest, SubmitAtPastTimeFiresImmediately) {
    Scheduler sched{2};
    auto past = Clock::now() - 1s;
    auto start = Clock::now();

    sched.submit_at(past, [] { return true; }).get();
    EXPECT_LT(Clock::now() - start, 500ms);
}

// ---- HIGH priority tasks complete before LOW priority tasks ----
TEST(SchedulerTest, HighPriorityBeforeLow) {
    Scheduler sched{1};

    std::promise<void> release;
    auto shared = release.get_future().share();
    sched.submit_priority(Priority::NORMAL, [shared] { shared.wait(); });

    std::this_thread::sleep_for(20ms);

    std::vector<int> order;
    std::mutex order_mtx;

    auto fLow  = sched.submit_priority(Priority::LOW,  [&] { std::unique_lock lk{order_mtx}; order.push_back(0); });
    auto fHigh = sched.submit_priority(Priority::HIGH, [&] { std::unique_lock lk{order_mtx}; order.push_back(1); });

    release.set_value();
    fLow.get();
    fHigh.get();

    ASSERT_EQ(order.size(), 2u);
    EXPECT_EQ(order[0], 1); // HIGH first
    EXPECT_EQ(order[1], 0); // LOW second
}

// ---- .then() chaining executes in correct order ----
TEST(SchedulerTest, ThenChainingOrder) {
    ThreadPool pool{4};

    std::vector<int> order;
    std::mutex mtx;

    auto fw1 = pool.submit([&] {
        std::unique_lock lk{mtx};
        order.push_back(1);
    });

    auto fw2 = fw1.then([&] {
        std::unique_lock lk{mtx};
        order.push_back(2);
    }, pool);

    auto fw3 = fw2.then([&] {
        std::unique_lock lk{mtx};
        order.push_back(3);
    }, pool);

    fw3.get();

    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], 1);
    EXPECT_EQ(order[1], 2);
    EXPECT_EQ(order[2], 3);
}

// ---- .then() propagates return values ----
TEST(SchedulerTest, ThenPropagatesValue) {
    ThreadPool pool{2};

    auto fw = pool.submit([] { return 6; })
                  .then([](int x) { return x * 7; }, pool);

    EXPECT_EQ(fw.get(), 42);
}

// ---- .then() propagates exceptions ----
TEST(SchedulerTest, ThenPropagatesException) {
    ThreadPool pool{2};

    auto fw = pool.submit([] -> int { throw std::runtime_error{"chain error"}; })
                  .then([](int x) { return x + 1; }, pool);

    EXPECT_THROW(fw.get(), std::runtime_error);
}

// ---- submit_priority uses pool's priority queue ----
TEST(SchedulerTest, SubmitPriorityDirectPath) {
    // submit_priority should work even without a time-heap item.
    Scheduler sched{2};
    std::atomic<int> cnt{0};
    std::vector<FutureWrapper<void>> futs;
    for (int i = 0; i < 100; ++i)
        futs.push_back(sched.submit_priority(Priority::NORMAL, [&cnt]{ ++cnt; }));
    for (auto& f : futs) f.get();
    EXPECT_EQ(cnt.load(), 100);
}
