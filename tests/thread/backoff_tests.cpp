#include <catch2/catch_test_macros.hpp>
#include <thread/Backoff.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace QProj::Concurrency;
using namespace std::chrono_literals;

namespace {
    template<typename F>
    void run_backoff_workers(size_t count, F&& function) {
        std::promise<void> start;
        auto signal = start.get_future().share();
        std::vector<std::jthread> workers;
        workers.reserve(count);

        try {
            for (size_t i = 0; i < count; ++i) {
                workers.emplace_back([&, i, signal] {
                    if (signal.wait_for(5s) == std::future_status::ready)
                        function(i);
                });
            }
        }
        catch (...) {
            start.set_value();
            throw;
        }

        start.set_value();
        for (auto& worker : workers)
            worker.join();
    }
}

static_assert(std::is_nothrow_default_constructible_v<Backoff>);
static_assert(std::is_nothrow_copy_constructible_v<Backoff>);
static_assert(std::is_nothrow_copy_assignable_v<Backoff>);
static_assert(std::is_nothrow_move_constructible_v<Backoff>);
static_assert(std::is_nothrow_move_assignable_v<Backoff>);
static_assert(std::is_nothrow_destructible_v<Backoff>);
static_assert(noexcept(std::declval<Backoff&>().wait()));
static_assert(noexcept(std::declval<Backoff&>().reset()));
static_assert(std::is_same_v<decltype(std::declval<Backoff&>().wait()), void>);
static_assert(std::is_same_v<decltype(std::declval<Backoff&>().reset()), void>);

TEST_CASE("Backoff: default construction and first wait", "[thread][backoff]") {
    Backoff backoff;
    backoff.wait();
    backoff.reset();
    backoff.wait();
    SUCCEED();
}

TEST_CASE("Backoff: repeated reset without waiting", "[thread][backoff]") {
    Backoff backoff;
    for (size_t i = 0; i < 10000; ++i)
        backoff.reset();
    backoff.wait();
    SUCCEED();
}

TEST_CASE("Backoff: progression across both stage boundaries", "[thread][backoff]") {
    Backoff backoff;
    constexpr std::array<size_t, 11> boundaries{0, 1, 7, 8, 9, 15, 30, 31, 32, 33, 64};
    for (auto boundary : boundaries) {
        backoff.reset();
        for (size_t i = 0; i < boundary; ++i)
            backoff.wait();
        backoff.wait();
        backoff.reset();
        backoff.wait();
    }
    SUCCEED();
}

TEST_CASE("Backoff: many complete escalation and reset cycles", "[thread][backoff][stress]") {
    Backoff backoff;
    for (size_t round = 0; round < 128; ++round) {
        for (size_t i = 0; i < 40; ++i)
            backoff.wait();
        backoff.reset();
    }
    SUCCEED();
}

TEST_CASE("Backoff: long saturated waiting sequence remains usable", "[thread][backoff][stress]") {
    Backoff backoff;
    for (size_t i = 0; i < 2048; ++i)
        backoff.wait();
    backoff.reset();
    for (size_t i = 0; i < 40; ++i)
        backoff.wait();
    SUCCEED();
}

TEST_CASE("Backoff: independent instances with different histories", "[thread][backoff]") {
    std::array<Backoff, 8> instances{};
    for (size_t i = 0; i < instances.size(); ++i) {
        for (size_t j = 0; j < i * 8; ++j)
            instances[i].wait();
    }
    for (size_t round = 0; round < 64; ++round) {
        instances[round % instances.size()].reset();
        for (auto& instance : instances)
            instance.wait();
    }
    SUCCEED();
}

TEST_CASE("Backoff: copied instances remain independently usable", "[thread][backoff]") {
    Backoff original;
    for (size_t i = 0; i < 40; ++i)
        original.wait();
    Backoff copy(original);
    Backoff assigned;
    assigned = original;
    original.reset();
    for (size_t i = 0; i < 40; ++i) {
        copy.wait();
        assigned.wait();
        original.wait();
        original.reset();
    }
    copy.reset();
    assigned.reset();
    copy.wait();
    assigned.wait();
    SUCCEED();
}

TEST_CASE("Backoff: moved instances and source remain usable", "[thread][backoff]") {
    Backoff source;
    for (size_t i = 0; i < 40; ++i)
        source.wait();
    Backoff target(std::move(source));
    Backoff assigned;
    assigned = std::move(target);
    source.reset();
    target.reset();
    assigned.reset();
    for (size_t i = 0; i < 40; ++i) {
        source.wait();
        target.wait();
        assigned.wait();
    }
    SUCCEED();
}

TEST_CASE("Backoff: deterministic mixed wait and reset sequences", "[thread][backoff][stress]") {
    Backoff backoff;
    uint32_t random = 0xA17F3C29u;
    for (size_t round = 0; round < 128; ++round) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        for (uint32_t i = 0; i < random % 65; ++i)
            backoff.wait();
        backoff.reset();
    }
    SUCCEED();
}

TEST_CASE("Backoff: independent per-thread instances under load", "[thread][backoff][stress]") {
    constexpr size_t workers = 64;
    constexpr size_t rounds = 32;
    std::array<size_t, workers> completed{};
    run_backoff_workers(workers, [&](size_t index) {
        Backoff backoff;
        for (size_t round = 0; round < rounds; ++round) {
            for (size_t i = 0; i < 8 + (index + round) % 33; ++i)
                backoff.wait();
            backoff.reset();
            ++completed[index];
        }
    });
    for (auto value : completed)
        REQUIRE(value == rounds);
}

TEST_CASE("Backoff: waits for a separately published signal", "[thread][backoff]") {
    std::atomic<bool> ready{};
    uint64_t payload{};
    std::jthread producer([&] {
        std::this_thread::sleep_for(2ms);
        payload = 0x123456789ABCDEF0ull;
        ready.store(true, std::memory_order_release);
    });
    Backoff backoff;
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!ready.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
        backoff.wait();
    const bool observed = ready.load(std::memory_order_acquire);
    REQUIRE(observed);
    REQUIRE(payload == 0x123456789ABCDEF0ull);
    backoff.reset();
}

TEST_CASE("Backoff: CAS retry loop preserves every increment", "[thread][backoff][stress]") {
    constexpr size_t workers = 16;
    constexpr size_t iterations = 20000;
    std::atomic<uint64_t> counter{};
    std::array<size_t, workers> completed{};
    run_backoff_workers(workers, [&](size_t index) {
        Backoff backoff;
        for (size_t i = 0; i < iterations; ++i) {
            auto expected = counter.load(std::memory_order_relaxed);
            while (!counter.compare_exchange_weak(expected, expected + 1, std::memory_order_relaxed))
                backoff.wait();
            backoff.reset();
            ++completed[index];
        }
    });
    REQUIRE(counter.load() == workers * iterations);
    for (auto value : completed)
        REQUIRE(value == iterations);
}

TEST_CASE("Backoff: contended atomic flag protects a shared counter", "[thread][backoff][stress]") {
    constexpr size_t workers = 16;
    constexpr size_t iterations = 4000;
    std::atomic_flag flag{};
    uint64_t counter{};
    uint64_t checksum{};
    std::array<size_t, workers> completed{};
    run_backoff_workers(workers, [&](size_t index) {
        Backoff backoff;
        for (size_t i = 0; i < iterations; ++i) {
            while (flag.test_and_set(std::memory_order_acquire))
                backoff.wait();
            backoff.reset();
            ++counter;
            checksum += counter;
            flag.clear(std::memory_order_release);
            ++completed[index];
        }
    });
    const uint64_t total = workers * iterations;
    REQUIRE(counter == total);
    REQUIRE(checksum == total * (total + 1) / 2);
    for (auto value : completed)
        REQUIRE(value == iterations);
}

TEST_CASE("Backoff: reusable polling across multiple producer consumer rounds", "[thread][backoff][stress]") {
    constexpr uint64_t rounds = 2000;
    std::atomic<uint64_t> produced{};
    std::atomic<uint64_t> consumed{};
    std::atomic<bool> cancelled{};
    uint64_t payload{};
    uint64_t sum{};
    auto deadline = std::chrono::steady_clock::now() + 20s;
    auto await = [&](std::atomic<uint64_t>& value, uint64_t target, Backoff& backoff) {
        while (value.load(std::memory_order_acquire) != target) {
            if (cancelled.load(std::memory_order_relaxed) || std::chrono::steady_clock::now() >= deadline) {
                cancelled.store(true, std::memory_order_relaxed);
                return false;
            }
            backoff.wait();
        }
        backoff.reset();
        return true;
    };
    std::jthread producer([&] {
        Backoff backoff;
        for (uint64_t i = 1; i <= rounds; ++i) {
            if (!await(consumed, i - 1, backoff))
                return;
            payload = i;
            produced.store(i, std::memory_order_release);
        }
    });
    std::jthread consumer([&] {
        Backoff backoff;
        for (uint64_t i = 1; i <= rounds; ++i) {
            if (!await(produced, i, backoff))
                return;
            sum += payload;
            consumed.store(i, std::memory_order_release);
        }
    });
    producer.join();
    consumer.join();
    REQUIRE_FALSE(cancelled.load());
    REQUIRE(produced.load() == rounds);
    REQUIRE(consumed.load() == rounds);
    REQUIRE(sum == rounds * (rounds + 1) / 2);
}
