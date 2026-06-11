/**
 * @file main.cpp
 * @brief Real-world usage examples for the thread pool library.
 *
 * Demonstrates:
 *  1. Parallel "image processing" (array chunking)
 *  2. Fibonacci with thread pool (naive – intentionally bad, explained below)
 *  3. Pipeline via .then() chaining
 *  4. Priority scheduling
 */

#include "thread_pool.hpp"
#include "scheduler.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <numeric>
#include <random>
#include <vector>

using namespace tpool;
using namespace std::chrono_literals;

// ============================================================
// 1. Parallel image processing simulation
// ============================================================
//
// Simulates applying a brightness transform to a large "pixel" buffer by
// splitting it into chunks and processing each chunk on a thread pool.

static void demo_parallel_image_processing() {
    std::cout << "\n=== 1. Parallel Image Processing ===\n";

    constexpr std::size_t kPixels = 1'000'000;
    constexpr int         kThreads = 8;
    constexpr std::size_t kChunks  = kThreads;

    std::vector<uint8_t> image(kPixels);
    std::iota(image.begin(), image.end(), 0); // fill 0,1,2,...

    ThreadPool pool{kThreads};

    std::size_t chunk_size = kPixels / kChunks;
    std::vector<FutureWrapper<void>> futures;
    futures.reserve(kChunks);

    auto t0 = std::chrono::steady_clock::now();

    for (std::size_t c = 0; c < kChunks; ++c) {
        std::size_t start = c * chunk_size;
        std::size_t end   = (c == kChunks - 1) ? kPixels : start + chunk_size;

        futures.push_back(pool.submit([&image, start, end] {
            // Brightness clamp: pixel = min(pixel + 50, 255)
            for (std::size_t i = start; i < end; ++i) {
                image[i] = static_cast<uint8_t>(std::min(image[i] + 50, 255));
            }
        }));
    }

    for (auto& f : futures) f.get();

    double ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();

    std::cout << "Processed " << kPixels << " pixels across " << kChunks
              << " threads in " << ms << " ms\n";
    std::cout << "First pixel: " << static_cast<int>(image[0])
              << "  Last pixel: " << static_cast<int>(image[kPixels - 1]) << '\n';
}

// ============================================================
// 2. Fibonacci (intentionally bad — demonstrates thread pool anti-pattern)
// ============================================================
//
// WHY THIS IS BAD:
//   Recursive fib(n) spawns ~2^n tasks.  Each task is trivially cheap
//   (a few nanoseconds of arithmetic) but submitting it to the pool
//   incurs mutex lock/unlock, queue push, and condition_variable overhead
//   (~500 ns–2 µs).  For n=20 that's over 1 million tasks — the scheduling
//   overhead dwarfs the actual work.
//
//   Thread pools shine when tasks are coarse-grained (≥ a few µs of compute).
//   For recursive divide-and-conquer, use std::async with a work-stealing
//   scheduler, Intel TBB task_group, or simply compute serially.

static long long fib_serial(int n) {
    if (n <= 1) return n;
    return fib_serial(n - 1) + fib_serial(n - 2);
}

static void demo_fibonacci_antipattern() {
    std::cout << "\n=== 2. Fibonacci (anti-pattern demo) ===\n";
    std::cout << "(Using serial computation for correctness; see comment for why\n"
                 " spawning a thread-pool task per fib call is pathological.)\n";

    constexpr int N = 30;
    auto t0 = std::chrono::steady_clock::now();
    long long result = fib_serial(N);
    double ms = std::chrono::duration<double, std::milli>(
                    std::chrono::steady_clock::now() - t0).count();

    std::cout << "fib(" << N << ") = " << result << "  (serial, " << ms << " ms)\n";
}

// ============================================================
// 3. Pipeline via .then() chaining
// ============================================================
//
// stage1: generate raw data
// stage2: transform data (receives stage1 result)
// stage3: aggregate (receives stage2 result)

static void demo_pipeline() {
    std::cout << "\n=== 3. Pipeline with .then() chaining ===\n";

    ThreadPool pool{4};

    auto fw = pool.submit([] {
                  // Stage 1: produce a vector
                  std::vector<int> v(100);
                  std::iota(v.begin(), v.end(), 1); // 1..100
                  std::cout << "  Stage 1: generated " << v.size() << " numbers\n";
                  return v;
              })
              .then([](std::vector<int> v) {
                  // Stage 2: square each element
                  for (auto& x : v) x *= x;
                  std::cout << "  Stage 2: squared all elements\n";
                  return v;
              }, pool)
              .then([](std::vector<int> v) {
                  // Stage 3: sum
                  long long total = std::accumulate(v.begin(), v.end(), 0LL);
                  std::cout << "  Stage 3: sum of squares = " << total << '\n';
                  return total;
              }, pool);

    long long result = fw.get();
    // Expected: 1^2 + 2^2 + ... + 100^2 = 338350
    std::cout << "Final result: " << result
              << "  (expected 338350)\n";
}

// ============================================================
// 4. Priority scheduling
// ============================================================
//
// Mix HIGH and LOW priority tasks through a single-threaded pool to show
// HIGH tasks drain first.

static void demo_priority() {
    std::cout << "\n=== 4. Priority Scheduling ===\n";

    // Single-thread pool + scheduler so ordering is deterministic.
    Scheduler sched{1};

    // Block the single worker.
    std::promise<void> release;
    auto shared = release.get_future().share();
    sched.submit_priority(Priority::NORMAL, [shared] { shared.wait(); });

    std::this_thread::sleep_for(20ms); // let the blocker reach the worker

    std::vector<std::string> order;
    std::mutex mtx;

    // Enqueue: LOW first, then HIGH.
    auto fL1 = sched.submit_priority(Priority::LOW,  [&]{ std::unique_lock l{mtx}; order.push_back("LOW-1"); });
    auto fL2 = sched.submit_priority(Priority::LOW,  [&]{ std::unique_lock l{mtx}; order.push_back("LOW-2"); });
    auto fH1 = sched.submit_priority(Priority::HIGH, [&]{ std::unique_lock l{mtx}; order.push_back("HIGH-1"); });
    auto fH2 = sched.submit_priority(Priority::HIGH, [&]{ std::unique_lock l{mtx}; order.push_back("HIGH-2"); });

    release.set_value(); // unblock

    fL1.get(); fL2.get(); fH1.get(); fH2.get();

    std::cout << "Execution order: ";
    for (const auto& s : order) std::cout << s << " ";
    std::cout << "\n(HIGH tasks should precede LOW tasks)\n";
}

// ============================================================
// Entry point
// ============================================================

int main() {
    demo_parallel_image_processing();
    demo_fibonacci_antipattern();
    demo_pipeline();
    demo_priority();

    std::cout << "\n=== All examples complete ===\n";
    return 0;
}
