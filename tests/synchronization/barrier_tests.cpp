#include <catch2/catch_test_macros.hpp>
#include <synchronization/Barrier.hpp>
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

static_assert(!std::is_copy_constructible_v<Barrier>);
static_assert(!std::is_move_constructible_v<Barrier>);
static_assert(!std::is_copy_assignable_v<Barrier>);
static_assert(!std::is_move_assignable_v<Barrier>);
static_assert(std::is_nothrow_destructible_v<Barrier>);
static_assert(std::is_nothrow_constructible_v<Barrier, uint64_t>);
static_assert(!std::is_default_constructible_v<Barrier>);
static_assert(!std::is_convertible_v<uint64_t, Barrier>);
static_assert(noexcept(std::declval<Barrier&>().arrive_and_wait()));

TEST_CASE("Barrier: single participant can reuse barrier", "[synchronization][barrier]") {
    Barrier barrier(1);
    for (size_t i = 0; i < 100000; ++i)
        barrier.arrive_and_wait();
    SUCCEED();
}

TEST_CASE("Barrier: phase visibility 2 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 2;
    constexpr size_t rounds = 10000;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> payload{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            if ((phase + id) % 7 == 0)
                std::this_thread::yield();
            payload[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            for (auto& value : payload)
                if (value.load(std::memory_order_relaxed) != phase)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : payload)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: phase visibility 4 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 4;
    constexpr size_t rounds = 3000;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> payload{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            if ((phase + id) % 7 == 0)
                std::this_thread::yield();
            payload[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            for (auto& value : payload)
                if (value.load(std::memory_order_relaxed) != phase)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : payload)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: phase visibility 8 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 8;
    constexpr size_t rounds = 300;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> payload{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            if ((phase + id) % 7 == 0)
                std::this_thread::yield();
            payload[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            for (auto& value : payload)
                if (value.load(std::memory_order_relaxed) != phase)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : payload)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: phase visibility 16 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 16;
    constexpr size_t rounds = 100;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> payload{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            if ((phase + id) % 7 == 0)
                std::this_thread::yield();
            payload[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            for (auto& value : payload)
                if (value.load(std::memory_order_relaxed) != phase)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : payload)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: phase visibility 32 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 32;
    constexpr size_t rounds = 20;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> payload{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            if ((phase + id) % 7 == 0)
                std::this_thread::yield();
            payload[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            for (auto& value : payload)
                if (value.load(std::memory_order_relaxed) != phase)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : payload)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: phase visibility 64 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 64;
    constexpr size_t rounds = 5;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> payload{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            if ((phase + id) % 7 == 0)
                std::this_thread::yield();
            payload[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            for (auto& value : payload)
                if (value.load(std::memory_order_relaxed) != phase)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : payload)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: fast reentry 2 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 2;
    constexpr size_t rounds = 10000;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> progress{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            progress[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            if ((phase + id) % 3 == 0)
                std::this_thread::yield();
            for (auto& value : progress)
                if (value.load(std::memory_order_relaxed) < phase)
                    ++errors[id];
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : progress)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: fast reentry 8 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 8;
    constexpr size_t rounds = 1000;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> progress{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            progress[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            if ((phase + id) % 3 == 0)
                std::this_thread::yield();
            for (auto& value : progress)
                if (value.load(std::memory_order_relaxed) < phase)
                    ++errors[id];
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : progress)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: fast reentry 16 participants", "[synchronization][barrier]") {
    constexpr size_t participants = 16;
    constexpr size_t rounds = 100;
    Barrier barrier(participants);
    std::array<std::atomic<size_t>, participants> progress{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            progress[id].store(phase, std::memory_order_relaxed);
            barrier.arrive_and_wait();
            if ((phase + id) % 3 == 0)
                std::this_thread::yield();
            for (auto& value : progress)
                if (value.load(std::memory_order_relaxed) < phase)
                    ++errors[id];
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
    for (auto& value : progress)
        REQUIRE(value.load() == rounds);
}

TEST_CASE("Barrier: last participant controls phase completion", "[synchronization][barrier]") {
    constexpr size_t participants = 8;
    Barrier barrier(participants);
    std::atomic<size_t> ready{};
    std::atomic<size_t> finished{};
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < participants - 1; ++i) {
        threads.emplace_back([&] {
            ready.fetch_add(1, std::memory_order_release);
            barrier.arrive_and_wait();
            finished.fetch_add(1, std::memory_order_relaxed);
        });
    }
    await_count(ready, participants - 1);
    for (size_t i = 0; i < 128; ++i)
        std::this_thread::yield();
    auto premature = finished.load(std::memory_order_relaxed);
    barrier.arrive_and_wait();
    for (auto& thread : threads)
        thread.join();
    REQUIRE(premature == 0);
    REQUIRE(finished.load() == participants - 1);
}

TEST_CASE("Barrier: ordinary non atomic payload across phases", "[synchronization][barrier]") {
    constexpr size_t participants = 4;
    constexpr size_t rounds = 2000;
    Barrier barrier(participants);
    std::array<uint64_t, participants> data{};
    std::array<size_t, participants> errors{};
    run_threads(participants, [&](size_t id) {
        for (size_t phase = 1; phase <= rounds; ++phase) {
            data[id] = phase * participants + id;
            barrier.arrive_and_wait();
            for (size_t i = 0; i < participants; ++i)
                if (data[i] != phase * participants + i)
                    ++errors[id];
            barrier.arrive_and_wait();
        }
    });
    for (auto value : errors)
        REQUIRE(value == 0);
}

TEST_CASE("Barrier: independent barriers of different sizes", "[synchronization][barrier]") {
    Barrier first(2);
    Barrier second(3);
    std::atomic<size_t> completed{};
    run_threads(5, [&](size_t id) {
        for (size_t phase = 0; phase < 200; ++phase) {
            if (id < 2)
                first.arrive_and_wait();
            else
                second.arrive_and_wait();
            completed.fetch_add(1, std::memory_order_relaxed);
        }
    });
    REQUIRE(completed.load() == 1000);
}
