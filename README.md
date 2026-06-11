# Thread Pool + Task Scheduler

A production-quality, header-lean C++20 thread pool and task scheduler library built from first principles. Designed as a portfolio project demonstrating systems-level C++ for SDE interviews at Microsoft, Google, Meta, Amazon, and Apple.

---

## What this is

A zero-dependency, header + small-`.cpp` library that gives you:

- **`ThreadPool`** — fixed-size worker pool with `std::future`-returning `submit()` and a priority-aware `submit_with_priority()`
- **`Scheduler`** — time-based (`submit_after`, `submit_at`) and priority-based scheduling on top of the pool
- **`FutureWrapper<T>`** — RAII future with `.then()` chaining and `is_ready()` non-blocking check
- **`TaskQueue<T>`** — standalone thread-safe FIFO queue usable independently

---

## Architecture

```
┌──────────────────────────────────────────────────────┐
│                    User code                         │
│  pool.submit(fn)          sched.submit_after(100ms)  │
│  pool.submit_with_priority(HIGH, fn)                 │
└────────────────────┬─────────────────────┬───────────┘
                     │                     │
          ┌──────────▼──────────┐   ┌──────▼──────────┐
          │    ThreadPool       │◄──│   Scheduler      │
          │  ┌───────────────┐  │   │  ┌────────────┐  │
          │  │ prio_queue    │  │   │  │ time heap  │  │
          │  │ (max-heap)    │  │   │  │ (min-heap) │  │
          │  ├───────────────┤  │   │  │ sched_     │  │
          │  │ fifo_queue    │  │   │  │ thread     │  │
          │  └───────────────┘  │   │  └────────────┘  │
          │  worker × N         │   └─────────────────┘
          │  (condition_var)    │
          └─────────────────────┘
```

Workers prefer `prio_queue` over `fifo_queue`. The scheduler thread sleeps via `condition_variable::wait_until` until the next scheduled time, then calls `pool.submit()`.

---

## Build

Requires: **CMake ≥ 3.16**, **GCC ≥ 13** or **Clang ≥ 16** (C++20), **internet access** for FetchContent (Google Test).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

### Run tests

```bash
cd build && ctest --output-on-failure
```

### Run benchmarks

```bash
./build/benchmarks/bench_main
```

### Run examples

```bash
./build/examples
```

---

## Key Design Decisions

### Why `condition_variable` over busy-wait?

Busy-waiting (`while (queue.empty()) {}`) burns 100% CPU on a core doing nothing useful. A `condition_variable` puts the thread to sleep in the kernel until signalled — zero CPU overhead while idle, sub-microsecond wake latency in practice.

```cpp
// Busy-wait (BAD) — wastes CPU
while (queue_.empty() && !stop_) { /* spin */ }

// Condition variable (GOOD) — zero CPU while sleeping
cv_.wait(lock, [this] { return !queue_.empty() || stop_; });
```

### Why `packaged_task` over raw `promise`?

`std::packaged_task` automatically handles both return values **and** exceptions — if the callable throws, the exception is stored in the shared state and re-thrown when `.get()` is called. With a raw `promise` you have to manually catch and forward every exception:

```cpp
// packaged_task (simple)
auto task = std::make_shared<std::packaged_task<R()>>(fn);
auto fut  = task->get_future();
(*task)(); // exceptions stored automatically

// raw promise (fragile)
std::promise<R> p;
try { p.set_value(fn()); }
catch (...) { p.set_exception(std::current_exception()); } // easy to forget
```

### Why fixed thread count over dynamic?

Dynamic thread pools (grow/shrink based on load) add significant complexity:
- Need a policy to decide when to add/remove threads
- Thread creation is expensive (~100 µs) — bad for latency spikes
- For CPU-bound work, more threads than cores hurts throughput

A fixed count equal to `hardware_concurrency()` is optimal for CPU-bound tasks and predictable for benchmarking. For I/O-bound work, an async I/O model (io_uring, ASIO) is the right tool anyway.

### RAII shutdown sequence

The destructor follows a strict order to avoid UB:

```
1. Set stop_ = true (under mutex so workers see it)
2. cv_.notify_all() — wakes all sleeping workers
3. Workers: see stop_ + empty queue → break out of loop
4. join() every thread — blocks until all in-flight tasks finish
```

No `detach()` anywhere. Detached threads are a dangling-reference hazard — they may access local variables that are already destroyed.

### Priority queue design

The pool maintains **two** queues:
- `prio_queue_` — `std::priority_queue` (max-heap by `Priority`)
- `fifo_queue_` — `std::queue` (FIFO for normal `submit()`)

Workers always drain `prio_queue_` before touching `fifo_queue_`. This lets `submit_with_priority()` cut ahead of normal tasks while keeping the common path (`submit()`) allocation-free and lock-contention minimal.

---

## Known Limitations & Possible Extensions

| Limitation | Extension |
|---|---|
| Fixed thread count | Dynamic pool with min/max bounds and idle timeout |
| No work-stealing | Per-thread deques + steal from neighbours (like TBB) |
| `.then()` uses a bridge thread | Inline continuation without extra thread |
| Priority ties are unordered | FIFO within same priority using sequence counter |
| No cancellation | `submit()` returns a cancellable token |
| No affinity control | Pin threads to specific CPU cores |
| Scheduler has single background thread | Multiple timer threads for finer granularity |

---

## Thread Safety

All public methods are thread-safe. The library is designed to pass:
- **ThreadSanitizer** (`-fsanitize=thread`) — no data races
- **AddressSanitizer** (`-fsanitize=address`) — no memory errors

Enable in CMake:
```bash
cmake -B build -DCMAKE_BUILD_TYPE=Debug -DUSE_TSAN=ON
cmake -B build -DCMAKE_BUILD_TYPE=Debug -DUSE_ASAN=ON
```

(ASAN and TSAN cannot be combined in the same binary.)

---

## Benchmark Results (example, 2-core VM)

```
Raw std::thread creation  vs  ThreadPool  (1000 tasks, best of 3 runs)
----------------------------------------------------------------------
Method                        Best (ms)      Throughput (k/s)
----------------------------------------------------------------------
Raw std::thread               42.17          23.7
ThreadPool (warm)              0.44        2251.9

Speedup: ~95x
```

The pool avoids thread creation overhead entirely — threads are pre-created and reused.

---

## License

MIT
