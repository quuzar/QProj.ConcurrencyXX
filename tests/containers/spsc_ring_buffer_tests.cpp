#include <catch2/catch_test_macros.hpp>
#include <containers/SPSCRingBuffer.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace QProj::Concurrency;
using namespace std::chrono_literals;

namespace {
    struct Lifetime {
        static inline std::atomic<int> live{};
        int value;

        explicit Lifetime(int v) : value(v) { live.fetch_add(1); }
        Lifetime(const Lifetime& other) : value(other.value) { live.fetch_add(1); }
        Lifetime(Lifetime&& other) noexcept : value(std::exchange(other.value, -1)) { live.fetch_add(1); }
        ~Lifetime() { live.fetch_sub(1); }
    };

    struct Throwing {
        static inline bool fail_construct{};
        static inline bool fail_move{};
        int value;

        explicit Throwing(int v) : value(v) {
            if (fail_construct) throw std::runtime_error("construction");
        }
        Throwing(const Throwing&) = default;
        Throwing(Throwing&& other) : value(other.value) {
            if (fail_move) throw std::runtime_error("move");
            other.value = -1;
        }
    };

    struct alignas(128) Aligned {
        uint64_t value;
        bool aligned;
        explicit Aligned(uint64_t v) : value(v), aligned(reinterpret_cast<std::uintptr_t>(this) % alignof(Aligned) == 0) {}
        Aligned(Aligned&& other) noexcept : value(other.value), aligned(other.aligned && reinterpret_cast<std::uintptr_t>(this) % alignof(Aligned) == 0) {}
    };

    struct Payload {
        uint64_t id;
        std::array<uint64_t, 8> data;
        explicit Payload(uint64_t value) : id(value) {
            for (uint64_t i = 0; i < data.size(); ++i)
                data[i] = (value * 0x9e3779b97f4a7c15ULL) ^ (i * 0xbf58476d1ce4e5b9ULL);
        }
        bool valid() const {
            for (uint64_t i = 0; i < data.size(); ++i)
                if (data[i] != ((id * 0x9e3779b97f4a7c15ULL) ^ (i * 0xbf58476d1ce4e5b9ULL))) return false;
            return true;
        }
    };
    static_assert(!std::is_copy_constructible_v<SPSCRingBuffer<int, 8>>);
    static_assert(!std::is_move_constructible_v<SPSCRingBuffer<int, 8>>);
    static_assert(!std::is_copy_assignable_v<SPSCRingBuffer<int, 8>>);
    static_assert(!std::is_move_assignable_v<SPSCRingBuffer<int, 8>>);
    static_assert(std::is_same_v<decltype(std::declval<SPSCRingBuffer<int, 8>&>().try_pop()), std::optional<int>>);
    static_assert(noexcept(std::declval<const SPSCRingBuffer<int, 8>&>().empty()));

    template<uint64_t capacity>
    void check_transfer(uint64_t n, bool observe = false) {
        SPSCRingBuffer<Payload, capacity> q;
        std::atomic<bool> start{}, stop{}, done{};
        std::atomic<bool> valid{true};
        uint64_t received{};
        auto deadline = std::chrono::steady_clock::now() + 30s;
        std::thread producer([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (uint64_t i = 0; i < n && !stop.load(); ++i) {
                while (!q.try_emplace(i)) {
                    if (stop.load() || std::chrono::steady_clock::now() >= deadline) { stop.store(true); return; }
                    std::this_thread::yield();
                }
                if (i % 257 == 0) std::this_thread::yield();
            }
        });
        std::thread consumer([&] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            while (received < n && !stop.load()) {
                if (auto v = q.try_pop()) {
                    if (v->id != received || !v->valid()) valid.store(false);
                    ++received;
                    if (received % 127 == 0) std::this_thread::yield();
                } else {
                    if (std::chrono::steady_clock::now() >= deadline) { stop.store(true); break; }
                    std::this_thread::yield();
                }
            }
            done.store(true, std::memory_order_release);
        });
        std::thread observer;
        if (observe) observer = std::thread([&] {
            while (!done.load(std::memory_order_acquire) && !stop.load()) {
                if (q.size() > capacity) valid.store(false);
                static_cast<void>(q.empty());
                static_cast<void>(q.full());
                std::this_thread::yield();
            }
        });
        start.store(true, std::memory_order_release);
        producer.join(); consumer.join();
        if (observer.joinable()) observer.join();
        REQUIRE_FALSE(stop.load());
        REQUIRE(valid.load());
        REQUIRE(received == n);
        REQUIRE(q.empty());
        REQUIRE(q.size() == 0);
        REQUIRE_FALSE(q.try_pop());
    }

    template<uint64_t capacity>
    void check_wrap() {
        SPSCRingBuffer<uint64_t, capacity> q;
        uint64_t written{}, read{};
        for (uint64_t i = 0; i < capacity; ++i) REQUIRE(q.try_push(written++));
        for (uint64_t round = 0; round < 1024; ++round) {
            REQUIRE(q.full());
            REQUIRE_FALSE(q.try_push(uint64_t{0}));
            auto v = q.try_pop();
            REQUIRE(v.has_value());
            REQUIRE(*v == read++);
            REQUIRE(q.size() == capacity - 1);
            REQUIRE(q.try_push(written++));
        }
        while (auto v = q.try_pop()) REQUIRE(*v == read++);
        REQUIRE(read == written);
        REQUIRE(q.empty());
    }
}

TEST_CASE("SPSCRingBuffer initial empty state", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<int, 8> q;
    const auto& view = q;
    REQUIRE(view.empty());
    REQUIRE_FALSE(view.full());
    REQUIRE(view.size() == 0);
    for (int i = 0; i < 128; ++i) REQUIRE_FALSE(q.try_pop());
    q.clear();
    REQUIRE(view.empty());
}

TEST_CASE("SPSCRingBuffer wraparound capacity 1", "[SPSCRingBuffer][containers]") {
    check_wrap<1>();
}

TEST_CASE("SPSCRingBuffer wraparound capacity 2", "[SPSCRingBuffer][containers]") {
    check_wrap<2>();
}

TEST_CASE("SPSCRingBuffer wraparound capacity 4", "[SPSCRingBuffer][containers]") {
    check_wrap<4>();
}

TEST_CASE("SPSCRingBuffer wraparound capacity 8", "[SPSCRingBuffer][containers]") {
    check_wrap<8>();
}

TEST_CASE("SPSCRingBuffer wraparound capacity 64", "[SPSCRingBuffer][containers]") {
    check_wrap<64>();
}

TEST_CASE("SPSCRingBuffer wraparound capacity 1024", "[SPSCRingBuffer][containers]") {
    check_wrap<1024>();
}

TEST_CASE("SPSCRingBuffer wraparound capacity 4096", "[SPSCRingBuffer][containers]") {
    check_wrap<4096>();
}

TEST_CASE("SPSCRingBuffer default capacity", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<int> q;
    for (int i = 0; i < 4096; ++i) REQUIRE(q.try_emplace(i));
    REQUIRE(q.full());
    REQUIRE_FALSE(q.try_emplace(-1));
    for (int i = 0; i < 4096; ++i) REQUIRE(q.try_pop() == i);
    REQUIRE(q.empty());
}

TEST_CASE("SPSCRingBuffer copy move and emplacement", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<std::string, 4> q;
    std::string text = "copy";
    REQUIRE(q.try_push(text));
    REQUIRE(q.try_push(std::string("move")));
    REQUIRE(q.try_emplace(5, 'x'));
    REQUIRE(text == "copy");
    REQUIRE(q.try_pop() == "copy");
    REQUIRE(q.try_pop() == "move");
    REQUIRE(q.try_pop() == "xxxxx");
}

TEST_CASE("SPSCRingBuffer failed push preserves move only argument", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<std::unique_ptr<int>, 1> q;
    auto a = std::make_unique<int>(11);
    auto b = std::make_unique<int>(22);
    REQUIRE(q.try_push(std::move(a)));
    REQUIRE_FALSE(a);
    REQUIRE_FALSE(q.try_push(std::move(b)));
    REQUIRE(b);
    REQUIRE(*b == 22);
    auto x = q.try_pop();
    REQUIRE(x.has_value());
    REQUIRE(**x == 11);
    REQUIRE(q.try_push(std::move(b)));
    REQUIRE_FALSE(b);
    auto y = q.try_pop();
    REQUIRE(y.has_value());
    REQUIRE(**y == 22);
}

TEST_CASE("SPSCRingBuffer no object constructed when full", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<Throwing, 1> q;
    REQUIRE(q.try_emplace(1));
    Throwing::fail_construct = true;
    bool threw = false, inserted = false;
    try { inserted = q.try_emplace(2); } catch (...) { threw = true; }
    Throwing::fail_construct = false;
    REQUIRE_FALSE(threw);
    REQUIRE_FALSE(inserted);
    REQUIRE(q.try_pop()->value == 1);
}

TEST_CASE("SPSCRingBuffer failed construction does not publish", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<Throwing, 4> q;
    REQUIRE(q.try_emplace(1));
    Throwing::fail_construct = true;
    bool threw = false;
    try { static_cast<void>(q.try_emplace(2)); } catch (const std::runtime_error&) { threw = true; }
    Throwing::fail_construct = false;
    REQUIRE(threw);
    REQUIRE(q.size() == 1);
    REQUIRE(q.try_emplace(3));
    REQUIRE(q.try_pop()->value == 1);
    REQUIRE(q.try_pop()->value == 3);
    REQUIRE(q.empty());
}

TEST_CASE("SPSCRingBuffer failed extraction does not release slot", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<Throwing, 1> q;
    REQUIRE(q.try_emplace(1));
    Throwing::fail_move = true;
    bool threw = false;
    try { static_cast<void>(q.try_pop()); } catch (const std::runtime_error&) { threw = true; }
    Throwing::fail_move = false;
    REQUIRE(threw);
    REQUIRE(q.full());
    REQUIRE_FALSE(q.try_emplace(2));
    REQUIRE(q.try_pop()->value == 1);
    REQUIRE(q.try_emplace(2));
    REQUIRE(q.try_pop()->value == 2);
}

TEST_CASE("SPSCRingBuffer lifetime across wrap clear and destruction", "[SPSCRingBuffer][containers]") {
    REQUIRE(Lifetime::live.load() == 0);
    {
        SPSCRingBuffer<Lifetime, 8> q;
        REQUIRE(Lifetime::live.load() == 0);
        for (int i = 0; i < 8; ++i) REQUIRE(q.try_emplace(i));
        REQUIRE(Lifetime::live.load() == 8);
        for (int i = 0; i < 2000; ++i) {
            REQUIRE(q.try_pop().has_value());
            REQUIRE(Lifetime::live.load() == 7);
            REQUIRE(q.try_emplace(i));
            REQUIRE(Lifetime::live.load() == 8);
        }
        q.clear();
        REQUIRE(Lifetime::live.load() == 0);
        q.clear();
        REQUIRE(q.try_emplace(12));
        REQUIRE(Lifetime::live.load() == 1);
    }
    REQUIRE(Lifetime::live.load() == 0);
}

TEST_CASE("SPSCRingBuffer overaligned storage through repeated reuse", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<Aligned, 8> q;
    for (uint64_t i = 0; i < 8192; ++i) {
        REQUIRE(q.try_emplace(i));
        auto v = q.try_pop();
        REQUIRE(v.has_value());
        REQUIRE(v->aligned);
        REQUIRE(v->value == i);
    }
}

TEST_CASE("SPSCRingBuffer random reference model", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<int, 32> q;
    std::deque<int> model;
    std::mt19937 rng(0x4172);
    for (int i = 0; i < 100000; ++i) {
        if (rng() % 64 == 0) { q.clear(); model.clear(); }
        else if (rng() % 2) {
            bool inserted = q.try_push(i);
            REQUIRE(inserted == (model.size() < 32));
            if (inserted) model.push_back(i);
        } else {
            auto value = q.try_pop();
            REQUIRE(value.has_value() == !model.empty());
            if (value) { REQUIRE(*value == model.front()); model.pop_front(); }
        }
        REQUIRE(q.size() == model.size());
        REQUIRE(q.empty() == model.empty());
        REQUIRE(q.full() == (model.size() == 32));
    }
}

TEST_CASE("SPSCRingBuffer clear with live objects crossing physical boundary", "[SPSCRingBuffer][containers]") {
    SPSCRingBuffer<int, 8> q;
    for (int i = 0; i < 8; ++i) REQUIRE(q.try_push(i));
    for (int i = 0; i < 5; ++i) REQUIRE(q.try_pop() == i);
    for (int i = 8; i < 13; ++i) REQUIRE(q.try_push(i));
    REQUIRE(q.full());
    q.clear();
    REQUIRE(q.empty());
    for (int i = 0; i < 8; ++i) REQUIRE(q.try_push(100 + i));
    for (int i = 0; i < 8; ++i) REQUIRE(q.try_pop() == 100 + i);
}

TEST_CASE("SPSCRingBuffer concurrent FIFO capacity 1", "[SPSCRingBuffer][containers]") {
    check_transfer<1>(20000);
}

TEST_CASE("SPSCRingBuffer concurrent FIFO capacity 2", "[SPSCRingBuffer][containers]") {
    check_transfer<2>(50000);
}

TEST_CASE("SPSCRingBuffer concurrent FIFO capacity 4", "[SPSCRingBuffer][containers]") {
    check_transfer<4>(100000);
}

TEST_CASE("SPSCRingBuffer concurrent FIFO capacity 64", "[SPSCRingBuffer][containers]") {
    check_transfer<64>(250000);
}

TEST_CASE("SPSCRingBuffer concurrent FIFO capacity 4096", "[SPSCRingBuffer][containers]") {
    check_transfer<4096>(500000);
}

TEST_CASE("SPSCRingBuffer concurrent observers never see invalid size", "[SPSCRingBuffer][containers]") {
    check_transfer<32>(150000, true);
}

TEST_CASE("SPSCRingBuffer producer publishes only after construction", "[SPSCRingBuffer][containers]") {
    struct Gate { std::atomic<bool> entered{}, release{}, expired{}; };
    struct Value {
        int value;
        Value(int v, Gate* gate) : value(v) {
            gate->entered.store(true, std::memory_order_release);
            auto deadline = std::chrono::steady_clock::now() + 10s;
            while (!gate->release.load(std::memory_order_acquire)) {
                if (std::chrono::steady_clock::now() >= deadline) { gate->expired.store(true); break; }
                std::this_thread::yield();
            }
        }
    };
    SPSCRingBuffer<Value, 1> q;
    Gate gate;
    bool pushed{};
    std::thread producer([&] { pushed = q.try_emplace(42, &gate); });
    auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!gate.entered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    bool entered = gate.entered.load(std::memory_order_acquire);
    bool empty = q.empty();
    bool early = q.try_pop().has_value();
    gate.release.store(true, std::memory_order_release);
    producer.join();
    REQUIRE(entered);
    REQUIRE_FALSE(gate.expired.load());
    REQUIRE(empty);
    REQUIRE_FALSE(early);
    REQUIRE(pushed);
    auto v = q.try_pop();
    REQUIRE(v.has_value());
    REQUIRE(v->value == 42);
}

TEST_CASE("SPSCRingBuffer consumer releases slot only after extraction", "[SPSCRingBuffer][containers]") {
    struct Gate { std::atomic<bool> entered{}, release{}, expired{}; };
    struct Value {
        int value;
        Gate* gate;
        Value(int v, Gate* g) : value(v), gate(g) {}
        Value(Value&& other) noexcept : value(other.value), gate(std::exchange(other.gate, nullptr)) {
            if (gate && !gate->entered.exchange(true)) {
                auto deadline = std::chrono::steady_clock::now() + 10s;
                while (!gate->release.load(std::memory_order_acquire)) {
                    if (std::chrono::steady_clock::now() >= deadline) { gate->expired.store(true); break; }
                    std::this_thread::yield();
                }
            }
        }
    };
    SPSCRingBuffer<Value, 1> q;
    Gate gate;
    REQUIRE(q.try_emplace(42, &gate));
    int received = -1;
    std::thread consumer([&] { auto v = q.try_pop(); if (v) received = v->value; });
    auto deadline = std::chrono::steady_clock::now() + 5s;
    while (!gate.entered.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    bool entered = gate.entered.load(std::memory_order_acquire);
    bool full = q.full();
    bool overwritten = q.try_emplace(77, nullptr);
    gate.release.store(true, std::memory_order_release);
    consumer.join();
    REQUIRE(entered);
    REQUIRE_FALSE(gate.expired.load());
    REQUIRE(full);
    REQUIRE_FALSE(overwritten);
    REQUIRE(received == 42);
    REQUIRE(q.try_emplace(99, nullptr));
    REQUIRE(q.try_pop()->value == 99);
}
