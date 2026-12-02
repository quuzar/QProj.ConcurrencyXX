#include <catch2/catch_test_macros.hpp>
#include <synchronization/Latch.hpp>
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

static_assert(!std::is_copy_constructible_v<Latch>);
static_assert(!std::is_move_constructible_v<Latch>);
static_assert(!std::is_copy_assignable_v<Latch>);
static_assert(!std::is_move_assignable_v<Latch>);
static_assert(std::is_nothrow_destructible_v<Latch>);
static_assert(std::is_nothrow_constructible_v<Latch, uint64_t>);
static_assert(!std::is_default_constructible_v<Latch>);
static_assert(!std::is_convertible_v<uint64_t, Latch>);
static_assert(noexcept(std::declval<const Latch&>().wait()));
static_assert(noexcept(std::declval<const Latch&>().try_wait()));
static_assert(noexcept(std::declval<Latch&>().count_down()));
static_assert(noexcept(std::declval<Latch&>().count_down(2)));
static_assert(noexcept(std::declval<Latch&>().arrive_and_wait()));
static_assert(noexcept(std::declval<Latch&>().arrive_and_wait(2)));

TEST_CASE("Latch: zero starts permanently open", "[synchronization][latch]") {
    Latch latch(0);
    REQUIRE(latch.try_wait());
    latch.wait();
    latch.count_down(0);
    latch.arrive_and_wait(0);
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: one count transitions exactly once", "[synchronization][latch]") {
    Latch latch(1);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down(0);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
    latch.wait();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: bulk decrement and exact boundary", "[synchronization][latch]") {
    Latch latch(4096);
    latch.count_down(2048);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down(2047);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: uint64 maximum count", "[synchronization][latch]") {
    constexpr auto maximum = std::numeric_limits<uint64_t>::max();
    Latch latch(maximum);
    latch.count_down(maximum - 1);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
    Latch bulk(maximum);
    bulk.count_down(maximum);
    REQUIRE(bulk.try_wait());
}

TEST_CASE("Latch: count_down never waits for remaining count", "[synchronization][latch]") {
    Latch latch(2);
    std::jthread first([&] { latch.count_down(); });
    first.join();
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: waiters do not pass until last decrement", "[synchronization][latch]") {
    constexpr size_t waiters = 32;
    Latch latch(3);
    std::atomic<size_t> ready{};
    std::atomic<size_t> completed{};
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < waiters; ++i) {
        threads.emplace_back([&] {
            ready.fetch_add(1, std::memory_order_release);
            latch.wait();
            completed.fetch_add(1, std::memory_order_relaxed);
        });
    }
    await_count(ready, waiters);
    latch.count_down(2);
    auto still_closed = !latch.try_wait();
    for (size_t i = 0; i < 128; ++i)
        std::this_thread::yield();
    auto premature = completed.load(std::memory_order_relaxed);
    latch.count_down();
    for (auto& thread : threads)
        thread.join();
    REQUIRE(still_closed);
    REQUIRE(premature == 0);
    REQUIRE(completed.load() == waiters);
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: concurrent decrement 2 threads", "[synchronization][latch]") {
    constexpr size_t participants = 2;
    constexpr size_t rounds = 10000;
    Latch latch(participants * rounds + 1);
    std::atomic<size_t> premature{};
    run_threads(participants, [&](size_t) {
        for (size_t i = 0; i < rounds; ++i) {
            latch.count_down();
            if (latch.try_wait())
                premature.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(premature.load() == 0);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: concurrent decrement 8 threads", "[synchronization][latch]") {
    constexpr size_t participants = 8;
    constexpr size_t rounds = 2000;
    Latch latch(participants * rounds + 1);
    std::atomic<size_t> premature{};
    run_threads(participants, [&](size_t) {
        for (size_t i = 0; i < rounds; ++i) {
            latch.count_down();
            if (latch.try_wait())
                premature.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(premature.load() == 0);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: concurrent decrement 32 threads", "[synchronization][latch]") {
    constexpr size_t participants = 32;
    constexpr size_t rounds = 500;
    Latch latch(participants * rounds + 1);
    std::atomic<size_t> premature{};
    run_threads(participants, [&](size_t) {
        for (size_t i = 0; i < rounds; ++i) {
            latch.count_down();
            if (latch.try_wait())
                premature.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(premature.load() == 0);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: concurrent decrement 64 threads", "[synchronization][latch]") {
    constexpr size_t participants = 64;
    constexpr size_t rounds = 100;
    Latch latch(participants * rounds + 1);
    std::atomic<size_t> premature{};
    run_threads(participants, [&](size_t) {
        for (size_t i = 0; i < rounds; ++i) {
            latch.count_down();
            if (latch.try_wait())
                premature.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(premature.load() == 0);
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: concurrent unequal bulk decrements", "[synchronization][latch]") {
    constexpr size_t participants = 32;
    Latch latch(participants * (participants + 1) / 2 + 1);
    run_threads(participants, [&](size_t id) {
        latch.count_down(id + 1);
    });
    REQUIRE_FALSE(latch.try_wait());
    latch.count_down();
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: arrive and wait publishes all 2 participants", "[synchronization][latch]") {
    constexpr size_t participants = 2;
    Latch latch(participants);
    std::array<std::atomic<size_t>, participants> data{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        data[id].store(id + 1, std::memory_order_relaxed);
        latch.arrive_and_wait();
        for (size_t i = 0; i < participants; ++i)
            if (data[i].load(std::memory_order_relaxed) != i + 1)
                ++errors[id];
    });
    REQUIRE(latch.try_wait());
    for (auto value : errors)
        REQUIRE(value == 0);
}

TEST_CASE("Latch: arrive and wait publishes all 8 participants", "[synchronization][latch]") {
    constexpr size_t participants = 8;
    Latch latch(participants);
    std::array<std::atomic<size_t>, participants> data{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        data[id].store(id + 1, std::memory_order_relaxed);
        latch.arrive_and_wait();
        for (size_t i = 0; i < participants; ++i)
            if (data[i].load(std::memory_order_relaxed) != i + 1)
                ++errors[id];
    });
    REQUIRE(latch.try_wait());
    for (auto value : errors)
        REQUIRE(value == 0);
}

TEST_CASE("Latch: arrive and wait publishes all 32 participants", "[synchronization][latch]") {
    constexpr size_t participants = 32;
    Latch latch(participants);
    std::array<std::atomic<size_t>, participants> data{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        data[id].store(id + 1, std::memory_order_relaxed);
        latch.arrive_and_wait();
        for (size_t i = 0; i < participants; ++i)
            if (data[i].load(std::memory_order_relaxed) != i + 1)
                ++errors[id];
    });
    REQUIRE(latch.try_wait());
    for (auto value : errors)
        REQUIRE(value == 0);
}

TEST_CASE("Latch: arrive and wait publishes all 64 participants", "[synchronization][latch]") {
    constexpr size_t participants = 64;
    Latch latch(participants);
    std::array<std::atomic<size_t>, participants> data{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        data[id].store(id + 1, std::memory_order_relaxed);
        latch.arrive_and_wait();
        for (size_t i = 0; i < participants; ++i)
            if (data[i].load(std::memory_order_relaxed) != i + 1)
                ++errors[id];
    });
    REQUIRE(latch.try_wait());
    for (auto value : errors)
        REQUIRE(value == 0);
}

TEST_CASE("Latch: weighted arrival and wait", "[synchronization][latch]") {
    constexpr size_t participants = 8;
    Latch latch(participants * (participants + 1) / 2);
    std::atomic<size_t> before{};
    std::atomic<size_t> errors{};
    run_threads(participants, [&](size_t id) {
        before.fetch_add(1, std::memory_order_relaxed);
        latch.arrive_and_wait(id + 1);
        if (before.load(std::memory_order_relaxed) != participants)
            errors.fetch_add(1, std::memory_order_relaxed);
    });
    REQUIRE(errors.load() == 0);
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: non atomic publication to independent observer", "[synchronization][latch]") {
    constexpr size_t participants = 8;
    Latch latch(participants);
    std::array<uint64_t, participants> payload{};
    std::atomic<size_t> errors{};
    std::jthread observer([&] {
        latch.wait();
        for (size_t i = 0; i < participants; ++i)
            if (payload[i] != i + 100)
                errors.fetch_add(1, std::memory_order_relaxed);
    });
    run_threads(participants, [&](size_t id) {
        payload[id] = id + 100;
        latch.count_down();
    });
    observer.join();
    REQUIRE(errors.load() == 0);
    REQUIRE(latch.try_wait());
}

TEST_CASE("Latch: late waiters pass permanently open latch", "[synchronization][latch]") {
    Latch latch(1);
    latch.count_down();
    std::atomic<size_t> completed{};
    run_threads(64, [&](size_t) {
        for (size_t i = 0; i < 100; ++i) {
            latch.wait();
            latch.arrive_and_wait(0);
            if (latch.try_wait())
                completed.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(completed.load() == 6400);
    REQUIRE(latch.try_wait());
}
