# CoreFlow

A C++20 thread pool that compares work stealing with a single shared queue.
Workers take the newest task from their own queue and steal the oldest task
from another queue when they run out. High priority goes first within each queue.

## Build and run

Requires CMake 3.20+ and a C++20 compiler. Tested with GCC 14 on Linux.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/benchmark 4
```

The argument sets the maximum worker count. On Linux, add `--pin` to set CPU
affinity or `--live` to show CPU use per frame (100% is one busy core).

## Submit a task

```cpp
#include "coreflow/scheduler.hpp"

int main() {
    coreflow::Scheduler pool(4);
    auto result = pool.submit([] { return 6 * 7; });
    return result.get() == 42 ? 0 : 1;
}
```

For dependencies, use [TaskGraph](include/coreflow/task_graph.hpp). Call
`run()` and `wait_idle()` from outside the pool. Blocking workers on other
tasks in the same pool can deadlock.

## Benchmark

Each task renders one row of a 960 × 640 Mandelbrot image. Rows near the
middle usually take longer. The benchmark checks every pixel against the
serial render and writes `mandelbrot.ppm`.

One run on Linux with a two-CPU quota, using `./build/benchmark 2`.
Times are medians of five renders after a warm-up.

| Policy | Workers | Time | Speedup |
| --- | ---: | ---: | ---: |
| Serial | 1 | 157.83 ms | 1.00× |
| Shared queue | 2 | 79.40 ms | 1.99× |
| Work stealing | 2 | 80.84 ms | 1.95× |

Both policies nearly halved render time. The faster policy varied between runs.
