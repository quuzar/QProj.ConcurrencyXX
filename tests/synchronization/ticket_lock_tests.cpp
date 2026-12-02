#include <catch2/catch_test_macros.hpp>
#include <synchronization/TicketLock.hpp>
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

static_assert(!std::is_copy_constructible_v<TicketLock>);
static_assert(!std::is_move_constructible_v<TicketLock>);
static_assert(!std::is_copy_assignable_v<TicketLock>);
static_assert(!std::is_move_assignable_v<TicketLock>);
static_assert(std::is_nothrow_destructible_v<TicketLock>);
static_assert(std::is_nothrow_default_constructible_v<TicketLock>);
static_assert(noexcept(std::declval<TicketLock&>().lock()));
static_assert(noexcept(std::declval<TicketLock&>().try_lock()));
static_assert(noexcept(std::declval<TicketLock&>().unlock()));

TEST_CASE("TicketLock: initially free and reusable", "[synchronization][ticket_lock]") {
    TicketLock lock;
    for (size_t i = 0; i < 10000; ++i) {
        REQUIRE(lock.try_lock());
        lock.unlock();
        lock.lock();
        lock.unlock();
    }
}

TEST_CASE("TicketLock: foreign try_lock fails while held", "[synchronization][ticket_lock]") {
    TicketLock lock;
    std::atomic<size_t> successes{};
    lock.lock();
    run_threads(32, [&](size_t) {
        for (size_t i = 0; i < 256; ++i) {
            if (lock.try_lock()) {
                successes.fetch_add(1, std::memory_order_relaxed);
                lock.unlock();
            }
        }
    });
    lock.unlock();
    REQUIRE(successes.load() == 0);
    REQUIRE(lock.try_lock());
    lock.unlock();
}

TEST_CASE("TicketLock: failed try_lock does not prevent later acquisition", "[synchronization][ticket_lock]") {
    TicketLock lock;
    lock.lock();
    std::atomic<bool> failed{};
    std::jthread other([&] {
        failed.store(!lock.try_lock(), std::memory_order_release);
        if (!failed.load(std::memory_order_relaxed))
            lock.unlock();
    });
    other.join();
    lock.unlock();
    REQUIRE(failed.load());
    std::atomic<size_t> completed{};
    run_threads(8, [&](size_t) {
        std::lock_guard guard(lock);
        completed.fetch_add(1, std::memory_order_relaxed);
    });
    REQUIRE(completed.load() == 8);
}

TEST_CASE("TicketLock: standard RAII lock wrappers", "[synchronization][ticket_lock]") {
    TicketLock lock;
    {
        std::lock_guard guard(lock);
    }
    {
        std::unique_lock guard(lock, std::defer_lock);
        REQUIRE_FALSE(guard.owns_lock());
        REQUIRE(guard.try_lock());
        REQUIRE(guard.owns_lock());
        guard.unlock();
        REQUIRE_FALSE(guard.owns_lock());
        guard.lock();
        REQUIRE(guard.owns_lock());
    }
    REQUIRE(lock.try_lock());
    lock.unlock();
}

TEST_CASE("TicketLock: blocking lock excludes a second thread", "[synchronization][ticket_lock]") {
    TicketLock lock;
    std::atomic<bool> started{};
    std::atomic<bool> entered{};
    lock.lock();
    std::jthread other([&] {
        started.store(true, std::memory_order_release);
        lock.lock();
        entered.store(true, std::memory_order_release);
        lock.unlock();
    });
    await(started);
    for (size_t i = 0; i < 128; ++i)
        std::this_thread::yield();
    auto premature = entered.load(std::memory_order_acquire);
    lock.unlock();
    other.join();
    REQUIRE_FALSE(premature);
    REQUIRE(entered.load());
}

TEST_CASE("TicketLock: exclusive stress 2 threads", "[synchronization][ticket_lock]") {
    TicketLock lock;
    constexpr size_t threads = 2;
    constexpr size_t rounds = 20000;
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> value{};
    std::array<size_t, threads> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            std::lock_guard guard(lock);
            if (active.fetch_add(1, std::memory_order_relaxed) != 0)
                errors.fetch_add(1, std::memory_order_relaxed);
            auto previous = value.load(std::memory_order_relaxed);
            if (i % 127 == 0)
                std::this_thread::yield();
            value.store(previous + 1, std::memory_order_relaxed);
            if (active.fetch_sub(1, std::memory_order_relaxed) != 1)
                errors.fetch_add(1, std::memory_order_relaxed);
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(value.load() == threads * rounds);
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("TicketLock: exclusive stress 8 threads", "[synchronization][ticket_lock]") {
    TicketLock lock;
    constexpr size_t threads = 8;
    constexpr size_t rounds = 300;
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> value{};
    std::array<size_t, threads> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            std::lock_guard guard(lock);
            if (active.fetch_add(1, std::memory_order_relaxed) != 0)
                errors.fetch_add(1, std::memory_order_relaxed);
            auto previous = value.load(std::memory_order_relaxed);
            if (i % 127 == 0)
                std::this_thread::yield();
            value.store(previous + 1, std::memory_order_relaxed);
            if (active.fetch_sub(1, std::memory_order_relaxed) != 1)
                errors.fetch_add(1, std::memory_order_relaxed);
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(value.load() == threads * rounds);
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("TicketLock: exclusive stress 32 threads", "[synchronization][ticket_lock]") {
    TicketLock lock;
    constexpr size_t threads = 32;
    constexpr size_t rounds = 20;
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> value{};
    std::array<size_t, threads> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            std::lock_guard guard(lock);
            if (active.fetch_add(1, std::memory_order_relaxed) != 0)
                errors.fetch_add(1, std::memory_order_relaxed);
            auto previous = value.load(std::memory_order_relaxed);
            if (i % 127 == 0)
                std::this_thread::yield();
            value.store(previous + 1, std::memory_order_relaxed);
            if (active.fetch_sub(1, std::memory_order_relaxed) != 1)
                errors.fetch_add(1, std::memory_order_relaxed);
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(value.load() == threads * rounds);
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("TicketLock: exclusive stress 64 threads", "[synchronization][ticket_lock]") {
    TicketLock lock;
    constexpr size_t threads = 64;
    constexpr size_t rounds = 8;
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<uint64_t> value{};
    std::array<size_t, threads> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            std::lock_guard guard(lock);
            if (active.fetch_add(1, std::memory_order_relaxed) != 0)
                errors.fetch_add(1, std::memory_order_relaxed);
            auto previous = value.load(std::memory_order_relaxed);
            if (i % 127 == 0)
                std::this_thread::yield();
            value.store(previous + 1, std::memory_order_relaxed);
            if (active.fetch_sub(1, std::memory_order_relaxed) != 1)
                errors.fetch_add(1, std::memory_order_relaxed);
            ++completed[id];
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(value.load() == threads * rounds);
    for (auto n : completed)
        REQUIRE(n == rounds);
}

TEST_CASE("TicketLock: mixed blocking and try_lock contention", "[synchronization][ticket_lock]") {
    TicketLock lock;
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<size_t> total{};
    run_threads(12, [&](size_t id) {
        for (size_t i = 0; i < 150; ++i) {
            if (id % 2 == 0)
                lock.lock();
            else
                while (!lock.try_lock())
                    std::this_thread::yield();
            if (active.fetch_add(1, std::memory_order_relaxed) != 0)
                errors.fetch_add(1, std::memory_order_relaxed);
            total.fetch_add(1, std::memory_order_relaxed);
            if (active.fetch_sub(1, std::memory_order_relaxed) != 1)
                errors.fetch_add(1, std::memory_order_relaxed);
            lock.unlock();
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(total.load() == 1800);
    REQUIRE(active.load() == 0);
}

TEST_CASE("TicketLock: release acquire publishes relaxed payload", "[synchronization][ticket_lock]") {
    TicketLock lock;
    std::atomic<uint64_t> first{};
    std::atomic<uint64_t> second{};
    std::atomic<bool> published{};
    std::atomic<size_t> errors{};
    for (uint64_t round = 1; round <= 256; ++round) {
        published.store(false, std::memory_order_relaxed);
        lock.lock();
        std::jthread reader([&] {
            while (!published.load(std::memory_order_relaxed))
                std::this_thread::yield();
            std::lock_guard guard(lock);
            if (first.load(std::memory_order_relaxed) != round ||
                second.load(std::memory_order_relaxed) != ~round)
                errors.fetch_add(1, std::memory_order_relaxed);
        });
        first.store(round, std::memory_order_relaxed);
        second.store(~round, std::memory_order_relaxed);
        published.store(true, std::memory_order_relaxed);
        lock.unlock();
        reader.join();
    }
    REQUIRE(errors.load() == 0);
}

TEST_CASE("TicketLock: independent locks do not interfere", "[synchronization][ticket_lock]") {
    TicketLock first;
    TicketLock second;
    first.lock();
    std::atomic<bool> acquired{};
    std::jthread other([&] {
        auto result = second.try_lock();
        acquired.store(result, std::memory_order_relaxed);
        if (result)
            second.unlock();
    });
    other.join();
    first.unlock();
    REQUIRE(acquired.load());
}
