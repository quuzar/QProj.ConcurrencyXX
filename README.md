# ConcurrencyXX

ConcurrencyXX is a C++23 header-only library providing synchronization
primitives, thread utilities, concurrent containers, and task execution.

The library includes both lock-based and lock-free algorithms with
explicit memory management and concurrency contracts.

## Components

### Synchronization

- `SpinLock` — atomic spin lock.
- `TicketLock` — FIFO spin lock.
- `RWSpinLock` — reader-writer spin lock.
- `Semaphore` — counting semaphore.
- `Barrier` — reusable synchronization barrier.
- `Latch` — countdown synchronization primitive.

### Thread

- `ThreadGroup` — thread ownership and management.
- `Backoff` — progressive spin, yield, and sleep strategy.

### Containers

- `ConcurrentStack<T>` — synchronized stack.
- `ConcurrentQueue<T>` — synchronized queue.
- `LockFreeStack<T>` — Treiber stack with Hazard Pointers.
- `LockFreeQueue<T>` — Michael-Scott queue with Epoch-Based Reclamation.
- `SPSCRingBuffer<T, Capacity>` — fixed-capacity SPSC ring buffer.

### Execution

- `Task` — move-only callable wrapper.
- `TaskQueue` — blocking task queue.
- `ThreadPool` — fixed-size worker pool.
- `TaskGroup` — task grouping and completion synchronization.

## Requirements

- C++23
- CMake 3.25+
- MSVC, Clang or GCC
- x86-64

No third-party runtime dependencies.

## Integration

```cmake
add_subdirectory(ConcurrencyXX)
target_link_libraries(your_target PRIVATE ConcurrencyXX)
```

Alternatively, add the `include/` directory to your compiler include paths.

All components are defined in the `QProj::Concurrency` namespace.

## Usage

### Lock-free containers

```cpp
#include <containers/LockFreeStack.hpp>
#include <containers/LockFreeQueue.hpp>

using namespace QProj::Concurrency;

int main() {
    LockFreeStack<int> stack;
    LockFreeQueue<int> queue;

    stack.push(42);
    queue.push(24);

    auto first = stack.try_pop();
    auto second = queue.try_pop();
}
```

### Task execution

```cpp
#include <execution/ThreadPool.hpp>
#include <execution/TaskGroup.hpp>

using namespace QProj::Concurrency;

int main() {
    ThreadPool pool(8);
    TaskGroup group(pool);

    auto first = group.submit([] {
        return 10;
    });

    auto second = group.submit([] {
        return 20;
    });

    group.wait();

    return first.get() + second.get() == 30 ? 0 : 1;
}
```

## Build and testing

The functional test suite uses Catch2.

```sh
cmake -S . -B _build/tests -DCONCURRENCYXX_BUILD_TESTS=ON
cmake --build _build/tests --config Release
ctest --test-dir _build/tests -C Release --output-on-failure
```

## Sanitizers

The standalone sanitizer suite provides stress testing for concurrent
containers using AddressSanitizer and UndefinedBehaviorSanitizer.

Native Windows toolchains:

- MSVC — ASan.
- clang-cl — ASan and UBSan.

Run the following commands from an appropriately configured
Windows developer environment with clang-cl and Ninja available:

```sh
cmake -S . -B _build/sanitizers -G Ninja -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCONCURRENCYXX_BUILD_TESTS=OFF -DCONCURRENCYXX_BUILD_SANITIZERS=ON

cmake --build _build/sanitizers

ctest --test-dir _build/sanitizers -L sanitizers --output-on-failure
```

### CLion

Create a CMake profile with the native clang-cl toolchain,
Ninja generator, and `RelWithDebInfo` build type.

CMake options:

```text
-DCONCURRENCYXX_BUILD_TESTS=OFF
-DCONCURRENCYXX_BUILD_SANITIZERS=ON
```

Available targets:

- `sanitizer_concurrent_stack`
- `sanitizer_concurrent_queue`
- `sanitizer_lock_free_stack`
- `sanitizer_lock_free_queue`
- `sanitizer_spsc_ring_buffer`

## CMake options

| Option | Description |
|---|---|
| `CONCURRENCYXX_BUILD_TESTS` | Build Catch2 tests |
| `CONCURRENCYXX_BUILD_SANITIZERS` | Build standalone sanitizer programs |

## Project structure

```text
ConcurrencyXX/
├── include/
│   ├── synchronization/
│   ├── thread/
│   ├── containers/
│   └── execution/
├── tests/
├── sanitizers/
├── CMakeLists.txt
└── README.md
```

## Version

`v0.1.0`