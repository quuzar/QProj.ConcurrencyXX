# ConcurrencyXX

ConcurrencyXX is a lightweight, header-only C++23 library providing
fundamental components for concurrent programming, synchronization,
concurrent data structures, thread management, and task execution.

ConcurrencyXX is part of the QProj library ecosystem.

## Version

`v0.1.0` — In development.

## Design

- C++23
- Header-only architecture
- Cross-platform implementations
- RAII-based resource management
- Contract-based interfaces
- Atomic synchronization primitives
- Concurrent and lock-free data structures
- Internal hazard pointer memory reclamation
- Explicit thread and task management
- No mandatory third-party dependencies
- Automated unit and stress testing

## Components

### Synchronization

| Component | Description | Status |
|---|---|---|
| SpinLock | Exclusive spin-based locking | Planned |
| TicketLock | FIFO ticket-based locking | Planned |
| RWSpinLock | Shared and exclusive spin-based locking | Planned |
| Semaphore | Counting synchronization primitive | Planned |
| Barrier | Reusable thread synchronization barrier | Planned |
| Latch | Single-use thread synchronization primitive | Planned |

### Containers

| Component | Description | Status |
|---|---|---|
| ConcurrentStack | Synchronized stack | Planned |
| ConcurrentQueue | Synchronized queue | Planned |
| LockFreeStack | Stack with hazard pointer reclamation | Planned |
| LockFreeQueue | Queue with hazard pointer reclamation | Planned |
| SPSCRingBuffer | Single-producer single-consumer ring buffer | Planned |
| MPMCRingBuffer | Multi-producer multi-consumer ring buffer | Planned |

Hazard pointer management is intended to remain an internal
implementation detail of the corresponding containers.

Progress guarantees will be documented individually for each
concurrent data structure.

### Thread

| Component | Description | Status |
|---|---|---|
| ThreadGroup | Thread group management | Planned |
| Backoff | Contention management | Planned |

### Execution

| Component | Description | Status |
|---|---|---|
| Task | Executable task representation | Planned |
| TaskQueue | Pending task management | Planned |
| ThreadPool | Worker thread management and task execution | Planned |
| TaskGroup | Task grouping and completion synchronization | Planned |

## Project Structure

```text
ConcurrencyXX/
├── include/
│   ├── synchronization/
│   ├── containers/
│   ├── thread/
│   └── execution/
├── tests/
│   ├── synchronization/
│   ├── containers/
│   ├── thread/
│   ├── execution/
│   ├── initialization.cpp
│   └── CMakeLists.txt
├── CMakeLists.txt
├── .gitignore
├── .gitattributes
└── README.md
```

## Namespace

All library components are provided within the following namespace:

```cpp
namespace QProj::Concurrency {
}
```

## Requirements

- C++23 compatible compiler
- CMake 3.25 or newer
- Platform thread support
- Git for automatic test dependency retrieval

Target development toolchains:

- MSVC
- Clang / clang-cl
- GCC

Platform-specific thread support is configured automatically
through CMake Threads.

Catch2 is required only for testing and is automatically
retrieved through CMake FetchContent.

## Build

Configure and build the project:

```sh
cmake -S . -B _build -DCMAKE_BUILD_TYPE=Release
cmake --build _build --config Release
```

To disable tests:

```sh
cmake -S . -B _build -DCONCURRENCYXX_BUILD_TESTS=OFF
```

## Testing

Run the test suite:

```sh
ctest --test-dir _build -C Release --output-on-failure
```

The planned test suite includes:

- Basic functionality tests
- Boundary condition tests
- Mutual exclusion tests
- Shared and exclusive locking tests
- Synchronization ordering tests
- Concurrent producer and consumer tests
- Concurrent container integrity tests
- Memory reclamation tests
- Object lifetime tests
- Move-only type support tests
- Task execution tests
- Thread pool lifecycle tests
- Randomized concurrent stress testing
- High-contention stress testing
- Large-scale operation testing

## Integration

ConcurrencyXX can be integrated into an existing CMake project:

```cmake
add_subdirectory(ConcurrencyXX)

target_link_libraries(Application PRIVATE
    ConcurrencyXX::ConcurrencyXX
)
```

Tests are disabled by default when ConcurrencyXX is included
as a subproject.

The library can also be used directly by adding its include
directory to the compiler's include paths and configuring
the required platform thread support.

## Initial Release Scope

Version 0.1.0 focuses on fundamental concurrency components
and correctness under concurrent access.

The following features are outside the scope of this release:

- Public memory reclamation framework
- Epoch-based reclamation
- Read-copy-update framework
- Work-stealing schedulers
- Coroutine schedulers
- Asynchronous input/output
- Distributed task execution
- NUMA-specific optimizations
- Hardware-specific synchronization optimizations

## Development

Future versions will focus on expanding concurrent data
structures, improving synchronization performance, extending
task execution capabilities, and integration with other
QProj libraries.
