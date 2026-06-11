#include "thread_pool.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <stdexcept>
#include <vector>
#include <numeric>

using namespace tpool;
using namespace std::chrono_literals;

// ---- Submit 1000 tasks, verify all complete ----
TEST(ThreadPoolTest, AllTasksComplete) {
    ThreadPool pool{4};
    constexpr int kTasks = 1000;
    std::atomic<int> counter{0};

    std::vector<FutureWrapper<void>> futures;
    futures.reserve(kTasks);

    for (int i = 0; i < kTasks; ++i) {
        futures.push_back(pool.submit([&counter] { ++counter; }));
    }
    for (auto& f : futures) f.get();

    EXPECT_EQ(counter.load(), kTasks);
}

// ---- Submit tasks returning values ----
TEST(ThreadPoolTest, FuturesResolveCorrectly) {
    ThreadPool pool{4};

    auto f1 = pool.submit([] { return 42; });
    auto f2 = pool.submit([] { return std::string{"hello"}; });
    auto f3 = pool.submit([](int x, int y) { return x + y; }, 10, 32);

    EXPECT_EQ(f1.get(), 42);
    EXPECT_EQ(f2.get(), "hello");
    EXPECT_EQ(f3.get(), 42);
}

// ---- Exception propagates through future ----
TEST(ThreadPoolTest, ExceptionPropagatesThroughFuture) {
    ThreadPool pool{2};

    auto f = pool.submit([] {
        throw std::runtime_error{"intentional"};
        return 0;
    });

    EXPECT_THROW({
        try { f.get(); }
        catch (const std::runtime_error& e) {
            EXPECT_STREQ(e.what(), "intentional");
            throw;
        }
    }, std::runtime_error);
}

// ---- 10 000 no-op tasks: no deadlock ----
TEST(ThreadPoolTest, TenThousandNoopTasks) {
    ThreadPool pool{std::thread::hardware_concurrency()};
    constexpr int kTasks = 10'000;
    std::atomic<int> done{0};

    std::vector<FutureWrapper<void>> futures;
    futures.reserve(kTasks);

    for (int i = 0; i < kTasks; ++i) {
        futures.push_back(pool.submit([&done] { ++done; }));
    }
    for (auto& f : futures) f.get();

    EXPECT_EQ(done.load(), kTasks);
}

// ---- Destructor cleans up cleanly mid-flight ----
TEST(ThreadPoolTest, DestructorMidFlight) {
    std::atomic<int> completed{0};
    {
        ThreadPool pool{4};
        // Submit a burst; we don't collect the futures — destructor must
        // wait for in-flight tasks and exit cleanly.
        for (int i = 0; i < 200; ++i) {
            pool.submit([&completed] {
                std::this_thread::sleep_for(1ms);
                ++completed;
            });
        }
        // pool destructor runs here
    }
    // All tasks that were dequeued before shutdown must have finished.
    // We just check there was no crash / hang (this test is for sanitizers).
    SUCCEED();
}

// ---- thread_count() reports correctly ----
TEST(ThreadPoolTest, ThreadCountCorrect) {
    ThreadPool pool4{4};
    EXPECT_EQ(pool4.thread_count(), 4u);

    ThreadPool pool1{1};
    EXPECT_EQ(pool1.thread_count(), 1u);
}

// ---- Multiple pools co-exist ----
TEST(ThreadPoolTest, MultiplePoolsCoexist) {
    ThreadPool p1{2}, p2{2};
    std::atomic<int> c1{0}, c2{0};

    std::vector<FutureWrapper<void>> f1, f2;
    for (int i = 0; i < 100; ++i) {
        f1.push_back(p1.submit([&c1] { ++c1; }));
        f2.push_back(p2.submit([&c2] { ++c2; }));
    }
    for (auto& f : f1) f.get();
    for (auto& f : f2) f.get();

    EXPECT_EQ(c1.load(), 100);
    EXPECT_EQ(c2.load(), 100);
}

// ---- is_ready() ----
TEST(ThreadPoolTest, IsReady) {
    ThreadPool pool{2};
    std::promise<void> blocker;
    auto blocker_fut = blocker.get_future().share();

    auto fw = pool.submit([blocker_fut] { blocker_fut.wait(); });
    EXPECT_FALSE(fw.is_ready());

    blocker.set_value();
    fw.get();
    EXPECT_TRUE(fw.is_ready());
}
