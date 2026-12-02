#include <catch2/catch_test_macros.hpp>
#include <synchronization/Semaphore.hpp>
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

static_assert(!std::is_copy_constructible_v<Semaphore>);
static_assert(!std::is_move_constructible_v<Semaphore>);
static_assert(!std::is_copy_assignable_v<Semaphore>);
static_assert(!std::is_move_assignable_v<Semaphore>);
static_assert(std::is_nothrow_destructible_v<Semaphore>);
static_assert(std::is_nothrow_constructible_v<Semaphore, uint64_t>);
static_assert(!std::is_default_constructible_v<Semaphore>);
static_assert(!std::is_convertible_v<uint64_t, Semaphore>);
static_assert(noexcept(std::declval<Semaphore&>().acquire()));
static_assert(noexcept(std::declval<Semaphore&>().try_acquire()));
static_assert(noexcept(std::declval<Semaphore&>().release()));
static_assert(noexcept(std::declval<Semaphore&>().release(2)));

TEST_CASE("Semaphore: zero permits rejects all attempts", "[synchronization][semaphore]") {
    Semaphore semaphore(0);
    std::atomic<size_t> successes{};
    run_threads(32, [&](size_t) {
        for (size_t i = 0; i < 1000; ++i)
            if (semaphore.try_acquire())
                successes.fetch_add(1, std::memory_order_relaxed);
    });
    REQUIRE(successes.load() == 0);
    semaphore.release();
    REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: single permit repeated reuse", "[synchronization][semaphore]") {
    Semaphore semaphore(1);
    for (size_t i = 0; i < 10000; ++i) {
        REQUIRE(semaphore.try_acquire());
        REQUIRE_FALSE(semaphore.try_acquire());
        semaphore.release();
    }
    semaphore.acquire();
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release();
}

TEST_CASE("Semaphore: bulk release and zero release", "[synchronization][semaphore]") {
    Semaphore semaphore(0);
    semaphore.release(0);
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release(4096);
    semaphore.release(0);
    for (size_t i = 0; i < 4096; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: full uint64 range without overflow", "[synchronization][semaphore]") {
    constexpr auto maximum = std::numeric_limits<uint64_t>::max();
    Semaphore semaphore(maximum);
    for (size_t i = 0; i < 1024; ++i)
        REQUIRE(semaphore.try_acquire());
    semaphore.release(1024);
    REQUIRE(semaphore.try_acquire());
    semaphore.release();
    Semaphore empty(0);
    empty.release(maximum);
    REQUIRE(empty.try_acquire());
    empty.release();
}

TEST_CASE("Semaphore: concurrent exact depletion 1 permits 32 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 1;
    constexpr size_t threads = 32;
    Semaphore semaphore(permits);
    std::array<size_t, threads> obtained{};
    run_threads(threads, [&](size_t id) {
        while (semaphore.try_acquire())
            ++obtained[id];
    });
    size_t total{};
    for (auto n : obtained)
        total += n;
    REQUIRE(total == permits);
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release(permits);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrent exact depletion 7 permits 32 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 7;
    constexpr size_t threads = 32;
    Semaphore semaphore(permits);
    std::array<size_t, threads> obtained{};
    run_threads(threads, [&](size_t id) {
        while (semaphore.try_acquire())
            ++obtained[id];
    });
    size_t total{};
    for (auto n : obtained)
        total += n;
    REQUIRE(total == permits);
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release(permits);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrent exact depletion 32 permits 32 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 32;
    constexpr size_t threads = 32;
    Semaphore semaphore(permits);
    std::array<size_t, threads> obtained{};
    run_threads(threads, [&](size_t id) {
        while (semaphore.try_acquire())
            ++obtained[id];
    });
    size_t total{};
    for (auto n : obtained)
        total += n;
    REQUIRE(total == permits);
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release(permits);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrent exact depletion 128 permits 32 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 128;
    constexpr size_t threads = 32;
    Semaphore semaphore(permits);
    std::array<size_t, threads> obtained{};
    run_threads(threads, [&](size_t id) {
        while (semaphore.try_acquire())
            ++obtained[id];
    });
    size_t total{};
    for (auto n : obtained)
        total += n;
    REQUIRE(total == permits);
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release(permits);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrent exact depletion 4096 permits 64 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 4096;
    constexpr size_t threads = 64;
    Semaphore semaphore(permits);
    std::array<size_t, threads> obtained{};
    run_threads(threads, [&](size_t id) {
        while (semaphore.try_acquire())
            ++obtained[id];
    });
    size_t total{};
    for (auto n : obtained)
        total += n;
    REQUIRE(total == permits);
    REQUIRE_FALSE(semaphore.try_acquire());
    semaphore.release(permits);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrency limit 1 permits 8 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 1;
    constexpr size_t threads = 8;
    constexpr size_t rounds = 3000;
    Semaphore semaphore(permits);
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<size_t> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id % 2 == 0)
                semaphore.acquire();
            else
                while (!semaphore.try_acquire())
                    std::this_thread::yield();
            if (active.fetch_add(1, std::memory_order_relaxed) >= permits)
                errors.fetch_add(1, std::memory_order_relaxed);
            if (i % 31 == 0)
                std::this_thread::yield();
            active.fetch_sub(1, std::memory_order_relaxed);
            semaphore.release();
            completed.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(completed.load() == threads * rounds);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrency limit 2 permits 16 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 2;
    constexpr size_t threads = 16;
    constexpr size_t rounds = 1000;
    Semaphore semaphore(permits);
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<size_t> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id % 2 == 0)
                semaphore.acquire();
            else
                while (!semaphore.try_acquire())
                    std::this_thread::yield();
            if (active.fetch_add(1, std::memory_order_relaxed) >= permits)
                errors.fetch_add(1, std::memory_order_relaxed);
            if (i % 31 == 0)
                std::this_thread::yield();
            active.fetch_sub(1, std::memory_order_relaxed);
            semaphore.release();
            completed.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(completed.load() == threads * rounds);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrency limit 7 permits 32 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 7;
    constexpr size_t threads = 32;
    constexpr size_t rounds = 400;
    Semaphore semaphore(permits);
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<size_t> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id % 2 == 0)
                semaphore.acquire();
            else
                while (!semaphore.try_acquire())
                    std::this_thread::yield();
            if (active.fetch_add(1, std::memory_order_relaxed) >= permits)
                errors.fetch_add(1, std::memory_order_relaxed);
            if (i % 31 == 0)
                std::this_thread::yield();
            active.fetch_sub(1, std::memory_order_relaxed);
            semaphore.release();
            completed.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(completed.load() == threads * rounds);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: concurrency limit 16 permits 64 threads", "[synchronization][semaphore]") {
    constexpr size_t permits = 16;
    constexpr size_t threads = 64;
    constexpr size_t rounds = 150;
    Semaphore semaphore(permits);
    std::atomic<size_t> active{};
    std::atomic<size_t> errors{};
    std::atomic<size_t> completed{};
    run_threads(threads, [&](size_t id) {
        for (size_t i = 0; i < rounds; ++i) {
            if (id % 2 == 0)
                semaphore.acquire();
            else
                while (!semaphore.try_acquire())
                    std::this_thread::yield();
            if (active.fetch_add(1, std::memory_order_relaxed) >= permits)
                errors.fetch_add(1, std::memory_order_relaxed);
            if (i % 31 == 0)
                std::this_thread::yield();
            active.fetch_sub(1, std::memory_order_relaxed);
            semaphore.release();
            completed.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(active.load() == 0);
    REQUIRE(completed.load() == threads * rounds);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: all permits can be held simultaneously", "[synchronization][semaphore]") {
    constexpr size_t permits = 16;
    Semaphore semaphore(permits);
    std::atomic<size_t> arrived{};
    std::atomic<bool> release{};
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < permits; ++i) {
        threads.emplace_back([&] {
            semaphore.acquire();
            arrived.fetch_add(1, std::memory_order_release);
            await(release);
            semaphore.release();
        });
    }
    await_count(arrived, permits);
    auto extra = semaphore.try_acquire();
    release.store(true, std::memory_order_release);
    for (auto& thread : threads)
        thread.join();
    REQUIRE_FALSE(extra);
    for (size_t i = 0; i < permits; ++i)
        REQUIRE(semaphore.try_acquire());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: zero initial permits and cross thread release", "[synchronization][semaphore]") {
    Semaphore semaphore(0);
    std::atomic<bool> started{};
    std::atomic<bool> finished{};
    std::jthread consumer([&] {
        started.store(true, std::memory_order_release);
        semaphore.acquire();
        finished.store(true, std::memory_order_release);
    });
    await(started);
    for (size_t i = 0; i < 128; ++i)
        std::this_thread::yield();
    auto premature = finished.load(std::memory_order_acquire);
    semaphore.release();
    consumer.join();
    REQUIRE_FALSE(premature);
    REQUIRE(finished.load());
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: many producers and consumers conserve permits", "[synchronization][semaphore]") {
    constexpr size_t producers = 8;
    constexpr size_t consumers = 16;
    constexpr size_t rounds = 1000;
    Semaphore semaphore(0);
    std::atomic<size_t> received{};
    run_threads(producers + consumers, [&](size_t id) {
        if (id < producers) {
            for (size_t i = 0; i < rounds; ++i)
                semaphore.release(2);
        } else {
            for (size_t i = 0; i < rounds; ++i) {
                semaphore.acquire();
                received.fetch_add(1, std::memory_order_relaxed);
            }
        }
    });
    REQUIRE(received.load() == producers * rounds * 2);
    REQUIRE_FALSE(semaphore.try_acquire());
}

TEST_CASE("Semaphore: release publishes payload and supports repeated handoff", "[synchronization][semaphore]") {
    Semaphore ready(0);
    Semaphore consumed(0);
    std::atomic<uint64_t> payload{};
    std::atomic<size_t> errors{};
    constexpr uint64_t rounds = 10000;
    std::jthread producer([&] {
        for (uint64_t i = 1; i <= rounds; ++i) {
            payload.store(i, std::memory_order_relaxed);
            ready.release();
            consumed.acquire();
        }
    });
    std::jthread consumer([&] {
        for (uint64_t i = 1; i <= rounds; ++i) {
            ready.acquire();
            if (payload.load(std::memory_order_relaxed) != i)
                errors.fetch_add(1, std::memory_order_relaxed);
            consumed.release();
        }
    });
    producer.join();
    consumer.join();
    REQUIRE(errors.load() == 0);
    REQUIRE_FALSE(ready.try_acquire());
    REQUIRE_FALSE(consumed.try_acquire());
}
