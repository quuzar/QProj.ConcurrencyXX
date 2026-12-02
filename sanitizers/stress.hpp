#pragma once
#include <atomic>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>
#include <utility>

namespace stress {
    inline void check(bool ok, const char* message) {
        if (!ok) {
            std::cerr << message << '\n';
            std::abort();
        }
    }

    struct Gate {
        std::atomic<bool> entered{};
        std::atomic<bool> release{};
    };

    struct alignas(128) Payload {
        static inline std::atomic<uint64_t> live{};
        uint64_t id{};
        std::unique_ptr<uint64_t[]> data;
        Gate* gate{};

        explicit Payload(uint64_t v, Gate* g = nullptr) {
            id = v;
            gate = g;
            data = std::make_unique<uint64_t[]>(16);
            for (uint64_t i = 0; i < 16; ++i)
                data[i] = id ^ (0x9e3779b97f4a7c15ULL * (i + 1));
            live.fetch_add(1, std::memory_order_relaxed);
            check(reinterpret_cast<uintptr_t>(this) % alignof(Payload) == 0, "alignment");
        }
        Payload(const Payload&) = delete;
        Payload& operator=(const Payload&) = delete;
        Payload& operator=(Payload&&) = delete;
        Payload(Payload&& other) noexcept {
            id = other.id;
            data = std::move(other.data);
            gate = std::exchange(other.gate, nullptr);
            live.fetch_add(1, std::memory_order_relaxed);
            check(reinterpret_cast<uintptr_t>(this) % alignof(Payload) == 0, "move alignment");
            if (gate && !gate->entered.exchange(true)) {
                gate->entered.notify_all();
                gate->release.wait(false);
            }
        }
        ~Payload() { live.fetch_sub(1, std::memory_order_relaxed); }
        bool valid() const noexcept {
            if (!data)
                return false;
            for (uint64_t i = 0; i < 16; ++i)
                if (data[i] != (id ^ (0x9e3779b97f4a7c15ULL * (i + 1))))
                    return false;
            return true;
        }
    };

    struct Throwing {
        static inline bool fail{};
        static inline uint64_t live{};
        uint64_t value{};
        explicit Throwing(uint64_t v) {
            if (fail)
                throw std::runtime_error("construction");
            value = v;
            ++live;
        }
        Throwing(const Throwing&) = delete;
        Throwing& operator=(const Throwing&) = delete;
        Throwing& operator=(Throwing&&) = delete;
        Throwing(Throwing&& other) {
            if (fail)
                throw std::runtime_error("move");
            value = other.value;
            ++live;
        }
        ~Throwing() { --live; }
    };

    template<template<typename> class Container, bool fifo>
    void sequential() {
        Container<Payload> q;
        for (uint64_t round = 0; round < 8; ++round) {
            check(q.empty() && !q.try_pop(), "initial empty");
            for (uint64_t i = 0; i < 1024; ++i)
                q.emplace(i);
            for (uint64_t i = 0; i < 1024; ++i) {
                auto v = q.try_pop();
                check(v && v->valid() && v->id == (fifo ? i : 1023 - i), "sequential order/payload");
            }
            for (uint64_t i = 0; i < 128; ++i)
                q.emplace(i);
            q.clear();
            check(q.empty() && Payload::live.load() == 0, "clear lifetime");
        }
    }

    template<template<typename> class Container>
    void mpmc(uint64_t producers, uint64_t consumers, uint64_t per_producer) {
        Container<Payload> q;
        const uint64_t total = producers * per_producer;
        std::vector<std::atomic<uint64_t>> seen(total);
        std::atomic<uint64_t> finished{}, consumed{};
        std::atomic<bool> start{};
        std::vector<std::thread> threads;
        for (uint64_t p = 0; p < producers; ++p) {
            threads.emplace_back([&, p] {
                start.wait(false);
                for (uint64_t i = 0; i < per_producer; ++i) {
                    q.emplace(p * per_producer + i);
                    if ((i & 63) == 0)
                        std::this_thread::yield();
                }
                finished.fetch_add(1);
            });
        }
        for (uint64_t c = 0; c < consumers; ++c) {
            threads.emplace_back([&] {
                start.wait(false);
                while (true) {
                    auto v = q.try_pop();
                    if (v) {
                        check(v->valid() && v->id < total, "concurrent payload corruption");
                        check(seen[v->id].fetch_add(1, std::memory_order_relaxed) == 0, "duplicate");
                        consumed.fetch_add(1, std::memory_order_relaxed);
                    }
                    else if (finished.load() == producers && q.empty())
                        break;
                    else
                        std::this_thread::yield();
                }
            });
        }
        start.store(true);
        start.notify_all();
        for (auto& t : threads)
            t.join();
        check(consumed.load() == total && q.empty(), "lost elements");
        for (auto& count : seen)
            check(count.load() == 1, "missing id");
        q.clear();
        check(Payload::live.load() == 0, "mpmc lifetime");
    }

    template<template<typename> class Container>
    void exceptions() {
        Container<Throwing> q;
        Throwing::fail = true;
        bool caught{};
        try { q.emplace(1); }
        catch (const std::runtime_error&) { caught = true; }
        check(caught && q.empty(), "failed construction");
        Throwing::fail = false;
        q.emplace(2);
        Throwing::fail = true;
        caught = false;
        try { (void)q.try_pop(); }
        catch (const std::runtime_error&) { caught = true; }
        check(caught, "move exception");
        Throwing::fail = false;
        q.clear();
        check(Throwing::live == 0, "exception lifetime");
        q.emplace(3);
        auto v = q.try_pop();
        check(v && v->value == 3, "reuse after exception");
        v.reset();
        q.clear();
        check(Throwing::live == 0, "reuse lifetime");
    }

    template<template<typename> class Container>
    void churn() {
        Container<Payload> a, b;
        for (uint64_t round = 0; round < 20; ++round) {
            std::vector<std::thread> threads;
            for (uint64_t i = 0; i < 16; ++i) {
                threads.emplace_back([&, i] {
                    for (uint64_t j = 0; j < 64; ++j) {
                        a.emplace(i * 64 + j);
                        b.emplace(i * 64 + j);
                        auto x = a.try_pop();
                        auto y = b.try_pop();
                        check(x && x->valid() && y && y->valid(), "thread churn");
                    }
                });
            }
            for (auto& t : threads)
                t.join();
            check(a.empty() && b.empty(), "churn drain");
        }
        a.clear();
        b.clear();
        check(Payload::live.load() == 0, "churn lifetime");
    }

    template<template<typename> class Container>
    void stalled_pop() {
        Gate gate;
        Container<Payload> q;
        q.emplace(999, &gate);
        std::thread stalled([&] {
            auto v = q.try_pop();
            check(v && v->id == 999 && v->valid(), "stalled payload");
        });
        gate.entered.wait(false);
        for (uint64_t i = 0; i < 4096; ++i) {
            q.emplace(i);
            auto v = q.try_pop();
            check(v && v->id == i && v->valid(), "progress with pinned reader");
        }
        gate.release.store(true);
        gate.release.notify_all();
        stalled.join();
        q.clear();
        check(Payload::live.load() == 0, "stalled lifetime");
    }

    template<template<typename> class Container, bool fifo, bool lock_free>
    int run() {
        std::cout << "sequential\n" << std::flush;
        sequential<Container, fifo>();
        std::cout << "exceptions\n" << std::flush;
        exceptions<Container>();
        for (auto config : {std::array<uint64_t, 3>{1, 1, 16000}, {8, 1, 4000}, {1, 8, 16000}, {8, 8, 4000}, {16, 16, 1000}}) {
            std::cout << "mpmc " << config[0] << ':' << config[1] << '\n' << std::flush;
            mpmc<Container>(config[0], config[1], config[2]);
        }
        if constexpr (lock_free) {
            std::cout << "thread churn\n" << std::flush;
            churn<Container>();
            std::cout << "stalled pop\n" << std::flush;
            stalled_pop<Container>();
        }
        std::cout << "PASS\n";
        return 0;
    }
}
