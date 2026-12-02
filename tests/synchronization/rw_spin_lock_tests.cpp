#include <catch2/catch_test_macros.hpp>
#include <synchronization/RWSpinLock.hpp>
#include <array>
#include <atomic>
#include <barrier>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace QProj::Concurrency;

namespace {
    template<typename F>
    void run_threads(size_t count, F&& function) {
        std::barrier start(static_cast<std::ptrdiff_t>(count));
        std::vector<std::jthread> threads;
        threads.reserve(count);

        for (size_t i = 0; i < count; ++i) {
            threads.emplace_back([&, i] {
                start.arrive_and_wait();
                function(i);
            });
        }

        for (auto& thread : threads)
            thread.join();
    }

    [[maybe_unused]] void await(const std::atomic<bool>& flag) {
        while (!flag.load(std::memory_order_acquire))
            std::this_thread::yield();
    }

    [[maybe_unused]] void await_count(const std::atomic<size_t>& value, size_t target) {
        while (value.load(std::memory_order_acquire) < target)
            std::this_thread::yield();
    }
}

static_assert(!std::is_copy_constructible_v<RWSpinLock>);
static_assert(!std::is_move_constructible_v<RWSpinLock>);
static_assert(!std::is_copy_assignable_v<RWSpinLock>);
static_assert(!std::is_move_assignable_v<RWSpinLock>);
static_assert(std::is_nothrow_destructible_v<RWSpinLock>);
static_assert(std::is_nothrow_default_constructible_v<RWSpinLock>);
static_assert(noexcept(std::declval<RWSpinLock&>().lock()));
static_assert(noexcept(std::declval<RWSpinLock&>().try_lock()));
static_assert(noexcept(std::declval<RWSpinLock&>().unlock()));
static_assert(noexcept(std::declval<RWSpinLock&>().lock_shared()));
static_assert(noexcept(std::declval<RWSpinLock&>().try_lock_shared()));
static_assert(noexcept(std::declval<RWSpinLock&>().unlock_shared()));

TEST_CASE("RWSpinLock: initial state and repeated mode transitions", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    for (size_t i = 0; i < 10000; ++i) {
        REQUIRE(lock.try_lock());
        lock.unlock();
        REQUIRE(lock.try_lock_shared());
        lock.unlock_shared();
        lock.lock();
        lock.unlock();
        lock.lock_shared();
        lock.unlock_shared();
    }
}

TEST_CASE("RWSpinLock: writer excludes foreign readers and writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    std::atomic<size_t> successes{};
    lock.lock();
    run_threads(32, [&](size_t) {
        for (size_t i = 0; i < 128; ++i) {
            if (lock.try_lock()) {
                successes.fetch_add(1, std::memory_order_relaxed);
                lock.unlock();
            }
            if (lock.try_lock_shared()) {
                successes.fetch_add(1, std::memory_order_relaxed);
                lock.unlock_shared();
            }
        }
    });
    lock.unlock();
    REQUIRE(successes.load() == 0);
    REQUIRE(lock.try_lock_shared());
    lock.unlock_shared();
}

TEST_CASE("RWSpinLock: reader excludes foreign writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    std::atomic<size_t> successes{};
    lock.lock_shared();
    run_threads(16, [&](size_t) {
        for (size_t i = 0; i < 256; ++i) {
            if (lock.try_lock()) {
                successes.fetch_add(1, std::memory_order_relaxed);
                lock.unlock();
            }
        }
    });
    lock.unlock_shared();
    REQUIRE(successes.load() == 0);
    REQUIRE(lock.try_lock());
    lock.unlock();
}

TEST_CASE("RWSpinLock: simultaneous shared ownership by 32 readers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 32;
    std::atomic<size_t> arrived{};
    std::atomic<bool> release{};
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < readers; ++i) {
        threads.emplace_back([&] {
            lock.lock_shared();
            arrived.fetch_add(1, std::memory_order_release);
            await(release);
            lock.unlock_shared();
        });
    }
    await_count(arrived, readers);
    auto writer = lock.try_lock();
    if (writer)
        lock.unlock();
    release.store(true, std::memory_order_release);
    for (auto& thread : threads)
        thread.join();
    REQUIRE_FALSE(writer);
    REQUIRE(lock.try_lock());
    lock.unlock();
}

TEST_CASE("RWSpinLock: writer waits for last reader", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    std::atomic<bool> held{};
    std::atomic<bool> release{};
    lock.lock_shared();
    std::jthread reader([&] {
        lock.lock_shared();
        held.store(true, std::memory_order_release);
        await(release);
        lock.unlock_shared();
    });
    await(held);
    lock.unlock_shared();
    auto premature = lock.try_lock();
    if (premature)
        lock.unlock();
    release.store(true, std::memory_order_release);
    reader.join();
    REQUIRE_FALSE(premature);
    REQUIRE(lock.try_lock());
    lock.unlock();
}

TEST_CASE("RWSpinLock: shared and exclusive RAII compatibility", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    {
        std::shared_lock guard(lock, std::defer_lock);
        REQUIRE(guard.try_lock());
        REQUIRE(guard.owns_lock());
        guard.unlock();
        guard.lock();
    }
    {
        std::unique_lock guard(lock, std::try_to_lock);
        REQUIRE(guard.owns_lock());
    }
    REQUIRE(lock.try_lock_shared());
    lock.unlock_shared();
}

TEST_CASE("RWSpinLock: mixed stress 2 readers 2 writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 2;
    constexpr size_t writers = 2;
    constexpr size_t rounds = 5000;
    std::atomic<size_t> active_readers{};
    std::atomic<size_t> active_writers{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> first{};
    std::atomic<uint64_t> second{~uint64_t{0}};
    std::array<size_t, readers + writers> completed{};
    run_threads(readers + writers, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id < readers) {
                if (id % 2 == 0)
                    lock.lock_shared();
                else
                    while (!lock.try_lock_shared())
                        std::this_thread::yield();
                active_readers.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto a = first.load(std::memory_order_relaxed);
                auto b = second.load(std::memory_order_relaxed);
                if (a != ~b)
                    errors.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_readers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock_shared();
            } else {
                if (id % 2 == 0)
                    lock.lock();
                else
                    while (!lock.try_lock())
                        std::this_thread::yield();
                if (active_writers.fetch_add(1, std::memory_order_relaxed) != 0 ||
                    active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto next = first.load(std::memory_order_relaxed) + 1;
                first.store(next, std::memory_order_relaxed);
                if (i % 127 == 0)
                    std::this_thread::yield();
                second.store(~next, std::memory_order_relaxed);
                if (active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_writers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock();
            }
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active_readers.load() == 0);
    REQUIRE(active_writers.load() == 0);
    REQUIRE(first.load() == writers * rounds);
    REQUIRE(second.load() == ~(uint64_t(writers) * rounds));
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("RWSpinLock: mixed stress 12 readers 4 writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 12;
    constexpr size_t writers = 4;
    constexpr size_t rounds = 1500;
    std::atomic<size_t> active_readers{};
    std::atomic<size_t> active_writers{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> first{};
    std::atomic<uint64_t> second{~uint64_t{0}};
    std::array<size_t, readers + writers> completed{};
    run_threads(readers + writers, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id < readers) {
                if (id % 2 == 0)
                    lock.lock_shared();
                else
                    while (!lock.try_lock_shared())
                        std::this_thread::yield();
                active_readers.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto a = first.load(std::memory_order_relaxed);
                auto b = second.load(std::memory_order_relaxed);
                if (a != ~b)
                    errors.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_readers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock_shared();
            } else {
                if (id % 2 == 0)
                    lock.lock();
                else
                    while (!lock.try_lock())
                        std::this_thread::yield();
                if (active_writers.fetch_add(1, std::memory_order_relaxed) != 0 ||
                    active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto next = first.load(std::memory_order_relaxed) + 1;
                first.store(next, std::memory_order_relaxed);
                if (i % 127 == 0)
                    std::this_thread::yield();
                second.store(~next, std::memory_order_relaxed);
                if (active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_writers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock();
            }
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active_readers.load() == 0);
    REQUIRE(active_writers.load() == 0);
    REQUIRE(first.load() == writers * rounds);
    REQUIRE(second.load() == ~(uint64_t(writers) * rounds));
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("RWSpinLock: mixed stress 4 readers 12 writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 4;
    constexpr size_t writers = 12;
    constexpr size_t rounds = 1500;
    std::atomic<size_t> active_readers{};
    std::atomic<size_t> active_writers{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> first{};
    std::atomic<uint64_t> second{~uint64_t{0}};
    std::array<size_t, readers + writers> completed{};
    run_threads(readers + writers, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id < readers) {
                if (id % 2 == 0)
                    lock.lock_shared();
                else
                    while (!lock.try_lock_shared())
                        std::this_thread::yield();
                active_readers.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto a = first.load(std::memory_order_relaxed);
                auto b = second.load(std::memory_order_relaxed);
                if (a != ~b)
                    errors.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_readers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock_shared();
            } else {
                if (id % 2 == 0)
                    lock.lock();
                else
                    while (!lock.try_lock())
                        std::this_thread::yield();
                if (active_writers.fetch_add(1, std::memory_order_relaxed) != 0 ||
                    active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto next = first.load(std::memory_order_relaxed) + 1;
                first.store(next, std::memory_order_relaxed);
                if (i % 127 == 0)
                    std::this_thread::yield();
                second.store(~next, std::memory_order_relaxed);
                if (active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_writers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock();
            }
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active_readers.load() == 0);
    REQUIRE(active_writers.load() == 0);
    REQUIRE(first.load() == writers * rounds);
    REQUIRE(second.load() == ~(uint64_t(writers) * rounds));
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("RWSpinLock: mixed stress 32 readers 4 writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 32;
    constexpr size_t writers = 4;
    constexpr size_t rounds = 300;
    std::atomic<size_t> active_readers{};
    std::atomic<size_t> active_writers{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> first{};
    std::atomic<uint64_t> second{~uint64_t{0}};
    std::array<size_t, readers + writers> completed{};
    run_threads(readers + writers, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id < readers) {
                if (id % 2 == 0)
                    lock.lock_shared();
                else
                    while (!lock.try_lock_shared())
                        std::this_thread::yield();
                active_readers.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto a = first.load(std::memory_order_relaxed);
                auto b = second.load(std::memory_order_relaxed);
                if (a != ~b)
                    errors.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_readers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock_shared();
            } else {
                if (id % 2 == 0)
                    lock.lock();
                else
                    while (!lock.try_lock())
                        std::this_thread::yield();
                if (active_writers.fetch_add(1, std::memory_order_relaxed) != 0 ||
                    active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto next = first.load(std::memory_order_relaxed) + 1;
                first.store(next, std::memory_order_relaxed);
                if (i % 127 == 0)
                    std::this_thread::yield();
                second.store(~next, std::memory_order_relaxed);
                if (active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_writers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock();
            }
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active_readers.load() == 0);
    REQUIRE(active_writers.load() == 0);
    REQUIRE(first.load() == writers * rounds);
    REQUIRE(second.load() == ~(uint64_t(writers) * rounds));
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("RWSpinLock: mixed stress 4 readers 32 writers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 4;
    constexpr size_t writers = 32;
    constexpr size_t rounds = 300;
    std::atomic<size_t> active_readers{};
    std::atomic<size_t> active_writers{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> first{};
    std::atomic<uint64_t> second{~uint64_t{0}};
    std::array<size_t, readers + writers> completed{};
    run_threads(readers + writers, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id < readers) {
                if (id % 2 == 0)
                    lock.lock_shared();
                else
                    while (!lock.try_lock_shared())
                        std::this_thread::yield();
                active_readers.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto a = first.load(std::memory_order_relaxed);
                auto b = second.load(std::memory_order_relaxed);
                if (a != ~b)
                    errors.fetch_add(1, std::memory_order_relaxed);
                if (active_writers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_readers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock_shared();
            } else {
                if (id % 2 == 0)
                    lock.lock();
                else
                    while (!lock.try_lock())
                        std::this_thread::yield();
                if (active_writers.fetch_add(1, std::memory_order_relaxed) != 0 ||
                    active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                auto next = first.load(std::memory_order_relaxed) + 1;
                first.store(next, std::memory_order_relaxed);
                if (i % 127 == 0)
                    std::this_thread::yield();
                second.store(~next, std::memory_order_relaxed);
                if (active_readers.load(std::memory_order_relaxed) != 0)
                    errors.fetch_add(1, std::memory_order_relaxed);
                active_writers.fetch_sub(1, std::memory_order_relaxed);
                lock.unlock();
            }
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active_readers.load() == 0);
    REQUIRE(active_writers.load() == 0);
    REQUIRE(first.load() == writers * rounds);
    REQUIRE(second.load() == ~(uint64_t(writers) * rounds));
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("RWSpinLock: writer publishes to many shared readers", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    std::atomic<uint64_t> payload{};
    std::atomic<size_t> errors{};
    lock.lock();
    std::vector<std::jthread> readers;
    for (size_t i = 0; i < 16; ++i) {
        readers.emplace_back([&] {
            std::shared_lock guard(lock);
            if (payload.load(std::memory_order_relaxed) != 0xABCDEF0123456789ULL)
                errors.fetch_add(1, std::memory_order_relaxed);
        });
    }
    payload.store(0xABCDEF0123456789ULL, std::memory_order_relaxed);
    lock.unlock();
    for (auto& thread : readers)
        thread.join();
    REQUIRE(errors.load() == 0);
}

TEST_CASE("RWSpinLock: last reader publishes all reader payloads to writer", "[synchronization][rw_spin_lock]") {
    RWSpinLock lock;
    constexpr size_t readers = 16;
    std::array<std::atomic<uint64_t>, readers> payload{};
    std::atomic<size_t> arrived{};
    std::atomic<bool> release{};
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < readers; ++i) {
        threads.emplace_back([&, i] {
            lock.lock_shared();
            arrived.fetch_add(1, std::memory_order_release);
            await(release);
            payload[i].store(i + 1, std::memory_order_relaxed);
            lock.unlock_shared();
        });
    }
    await_count(arrived, readers);
    release.store(true, std::memory_order_release);
    lock.lock();
    size_t errors{};
    for (size_t i = 0; i < readers; ++i)
        if (payload[i].load(std::memory_order_relaxed) != i + 1)
            ++errors;
    lock.unlock();
    for (auto& thread : threads)
        thread.join();
    REQUIRE(errors == 0);
}
