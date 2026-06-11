/**
 * @file bench_main.cpp
 * @brief Manual micro-benchmarks comparing raw thread creation vs ThreadPool.
 *
 * Uses std::chrono for timing (no external benchmark library required).
 * Prints a formatted table to stdout.
 */

#include "thread_pool.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <thread>
#include <vector>
#include <sstream>

using namespace tpool;
using namespace std::chrono;

// ---- helpers ----

static double elapsed_ms(steady_clock::time_point t0) {
    return duration<double, std::milli>(steady_clock::now() - t0).count();
}

// ---- Benchmark: raw thread creation for N tasks ----
static double bench_raw_threads(int n_tasks) {
    std::atomic<int> counter{0};
    auto t0 = steady_clock::now();

    std::vector<std::thread> threads;
    threads.reserve(n_tasks);
    for (int i = 0; i < n_tasks; ++i) {
        threads.emplace_back([&counter] { ++counter; });
    }
    for (auto& t : threads) t.join();

    return elapsed_ms(t0);
}

// ---- Benchmark: thread pool for N tasks ----
static double bench_thread_pool(ThreadPool& pool, int n_tasks) {
    std::atomic<int> counter{0};
    std::vector<FutureWrapper<void>> futs;
    futs.reserve(n_tasks);

    auto t0 = steady_clock::now();
    for (int i = 0; i < n_tasks; ++i) {
        futs.push_back(pool.submit([&counter] { ++counter; }));
    }
    for (auto& f : futs) f.get();

    return elapsed_ms(t0);
}

// ---- Throughput: tasks/second at various thread counts ----
static double bench_throughput(std::size_t thread_count, int n_tasks) {
    ThreadPool pool{thread_count};
    std::atomic<int> counter{0};
    std::vector<FutureWrapper<void>> futs;
    futs.reserve(n_tasks);

    auto t0 = steady_clock::now();
    for (int i = 0; i < n_tasks; ++i) {
        futs.push_back(pool.submit([&counter] { ++counter; }));
    }
    for (auto& f : futs) f.get();

    double ms = elapsed_ms(t0);
    return (n_tasks / ms) * 1000.0; // tasks per second
}

// ---- Formatting helpers ----

static void print_separator(int width = 70) {
    std::cout << std::string(width, '-') << '\n';
}

static void print_header(const std::string& title) {
    print_separator();
    std::cout << "  " << title << '\n';
    print_separator();
}

int main() {
    constexpr int kSmallN  = 1'000;
    constexpr int kLargeN  = 10'000;
    constexpr int kRuns    = 3;

    std::cout << "\n=== Thread Pool Benchmark Suite ===\n\n";

    // ---- Raw thread vs pool comparison ----
    print_header("Raw std::thread creation  vs  ThreadPool  (" +
                 std::to_string(kSmallN) + " tasks, best of " +
                 std::to_string(kRuns) + " runs)");
    std::cout << std::left
              << std::setw(30) << "Method"
              << std::setw(15) << "Best (ms)"
              << std::setw(15) << "Throughput (k/s)" << '\n';
    print_separator();

    // Raw threads
    double best_raw = 1e9;
    for (int r = 0; r < kRuns; ++r) {
        double ms = bench_raw_threads(kSmallN);
        if (ms < best_raw) best_raw = ms;
    }
    std::cout << std::setw(30) << "Raw std::thread"
              << std::setw(15) << std::fixed << std::setprecision(2) << best_raw
              << std::setw(15) << std::fixed << std::setprecision(1)
              << (kSmallN / best_raw) << '\n';

    // Thread pool (warm up run first)
    {
        ThreadPool warm{std::thread::hardware_concurrency()};
        bench_thread_pool(warm, 100);
    }
    ThreadPool pool{std::thread::hardware_concurrency()};
    double best_pool = 1e9;
    for (int r = 0; r < kRuns; ++r) {
        double ms = bench_thread_pool(pool, kSmallN);
        if (ms < best_pool) best_pool = ms;
    }
    std::cout << std::setw(30) << "ThreadPool (warm)"
              << std::setw(15) << std::fixed << std::setprecision(2) << best_pool
              << std::setw(15) << std::fixed << std::setprecision(1)
              << (kSmallN / best_pool) << '\n';

    std::cout << "\nSpeedup: " << std::fixed << std::setprecision(2)
              << (best_raw / best_pool) << "x\n\n";

    // ---- Throughput at varying thread counts ----
    print_header("Throughput at varying thread counts (" +
                 std::to_string(kLargeN) + " no-op tasks)");
    std::cout << std::left
              << std::setw(20) << "Threads"
              << std::setw(20) << "Tasks/second" << '\n';
    print_separator();

    for (std::size_t tc : {1u, 2u, 4u, 8u, 16u}) {
        if (tc > std::thread::hardware_concurrency() * 2) break;
        double tps = bench_throughput(tc, kLargeN);
        std::cout << std::setw(20) << tc
                  << std::setw(20) << std::fixed << std::setprecision(0)
                  << tps << '\n';
    }

    std::cout << '\n';
    print_separator();
    std::cout << "  Note: no-op tasks are queue/scheduling overhead only.\n";
    std::cout << "  Real-world throughput depends on task compute vs overhead.\n";
    print_separator();
    std::cout << '\n';

    return 0;
}
