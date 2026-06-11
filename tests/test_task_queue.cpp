#include "task_queue.hpp"

#include <gtest/gtest.h>

#include <thread>
#include <vector>
#include <atomic>
#include <chrono>
#include <functional>

using namespace tpool;
using Queue = TaskQueue<int>;

// ---- FIFO ordering ----
TEST(TaskQueueTest, FifoOrdering) {
    Queue q;
    q.push(1);
    q.push(2);
    q.push(3);

    EXPECT_EQ(q.pop().value(), 1);
    EXPECT_EQ(q.pop().value(), 2);
    EXPECT_EQ(q.pop().value(), 3);
}

// ---- Size and empty ----
TEST(TaskQueueTest, SizeAndEmpty) {
    Queue q;
    EXPECT_TRUE(q.empty());
    EXPECT_EQ(q.size(), 0u);

    q.push(42);
    EXPECT_FALSE(q.empty());
    EXPECT_EQ(q.size(), 1u);

    q.pop();
    EXPECT_TRUE(q.empty());
}

// ---- try_pop returns nullopt on empty queue ----
TEST(TaskQueueTest, TryPopEmptyReturnsNullopt) {
    Queue q;
    auto result = q.try_pop();
    EXPECT_FALSE(result.has_value());
}

// ---- Blocking pop wakes when item is pushed ----
TEST(TaskQueueTest, BlockingPopWakesOnPush) {
    Queue q;
    int received = -1;

    std::thread consumer([&] {
        auto val = q.pop();
        if (val) received = *val;
    });

    std::this_thread::sleep_for(std::chrono::milliseconds{30});
    EXPECT_EQ(received, -1); // still sleeping

    q.push(99);
    consumer.join();
    EXPECT_EQ(received, 99);
}

// ---- shutdown() unblocks all waiting threads ----
TEST(TaskQueueTest, ShutdownUnblocksWaiters) {
    Queue q;
    std::atomic<int> woke{0};

    std::vector<std::thread> threads;
    threads.reserve(8);
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&] {
            auto val = q.pop();
            if (!val) ++woke;
        });
    }

    std::this_thread::sleep_for(std::chrono::milliseconds{30});
    q.shutdown();

    for (auto& t : threads) t.join();
    EXPECT_EQ(woke.load(), 8);
}

// ---- push after shutdown is a no-op ----
TEST(TaskQueueTest, PushAfterShutdownDropped) {
    Queue q;
    q.shutdown();
    q.push(1);
    EXPECT_TRUE(q.empty());
}

// ---- Concurrent pushes from multiple threads ----
TEST(TaskQueueTest, ConcurrentPushes) {
    TaskQueue<int> q;
    constexpr int kProducers = 8;
    constexpr int kPerProducer = 1000;

    std::vector<std::thread> producers;
    producers.reserve(kProducers);

    for (int p = 0; p < kProducers; ++p) {
        producers.emplace_back([&q, p] {
            for (int i = 0; i < kPerProducer; ++i) {
                q.push(p * kPerProducer + i);
            }
        });
    }
    for (auto& t : producers) t.join();

    EXPECT_EQ(q.size(), static_cast<std::size_t>(kProducers * kPerProducer));
}

// ---- Concurrent push/pop ----
TEST(TaskQueueTest, ConcurrentPushPop) {
    TaskQueue<int> q;
    std::atomic<int> sum{0};
    constexpr int kItems = 10'000;

    std::thread producer([&] {
        for (int i = 1; i <= kItems; ++i) q.push(i);
    });

    std::thread consumer([&] {
        int count = 0;
        while (count < kItems) {
            if (auto v = q.try_pop()) {
                sum += *v;
                ++count;
            } else {
                std::this_thread::yield();
            }
        }
    });

    producer.join();
    consumer.join();

    int expected = kItems * (kItems + 1) / 2;
    EXPECT_EQ(sum.load(), expected);
}
