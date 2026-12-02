#include <catch2/catch_test_macros.hpp>
#include <containers/ConcurrentStack.hpp>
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
    static_assert(!std::is_copy_constructible_v<ConcurrentStack<int>>);
    static_assert(!std::is_move_constructible_v<ConcurrentStack<int>>);
    static_assert(!std::is_copy_assignable_v<ConcurrentStack<int>>);
    static_assert(!std::is_move_assignable_v<ConcurrentStack<int>>);
    static_assert(std::is_same_v<decltype(std::declval<ConcurrentStack<int>&>().try_pop()), std::optional<int>>);
    static_assert(noexcept(std::declval<const ConcurrentStack<int>&>().empty()));

    using Buffer = ConcurrentStack<uint64_t>;

    std::vector<uint64_t> drain(Buffer& q) {
        std::vector<uint64_t> result;
        while (auto v = q.try_pop()) result.push_back(*v);
        return result;
    }

    void require_exact(std::vector<uint64_t> values, uint64_t n) {
        std::sort(values.begin(), values.end());
        REQUIRE(values.size() == n);
        for (uint64_t i = 0; i < n; ++i) REQUIRE(values[i] == i);
    }

    void parallel_push_pop(uint64_t producers, uint64_t consumers, uint64_t per) {
        Buffer q;
        std::atomic<uint64_t> finished{};
        std::atomic<bool> start{};
        std::atomic<bool> timeout{};
        std::vector<std::vector<uint64_t>> results(consumers);
        std::vector<std::thread> workers;
        auto deadline = std::chrono::steady_clock::now() + 30s;
        for (uint64_t p = 0; p < producers; ++p) {
            workers.emplace_back([&, p] {
                while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
                for (uint64_t i = 0; i < per; ++i) {
                    if (timeout.load(std::memory_order_relaxed)) break;
                    q.push(p * per + i);
                    if (i % 31 == 0) std::this_thread::yield();
                }
                finished.fetch_add(1, std::memory_order_release);
            });
        }
        for (uint64_t c = 0; c < consumers; ++c) {
            workers.emplace_back([&, c] {
                while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
                auto& values = results[c];
                while (!timeout.load(std::memory_order_relaxed)) {
                    bool done = finished.load(std::memory_order_acquire) == producers;
                    if (auto v = q.try_pop()) values.push_back(*v);
                    else if (done) break;
                    else std::this_thread::yield();
                    if (std::chrono::steady_clock::now() >= deadline || values.size() > producers * per)
                        timeout.store(true, std::memory_order_relaxed);
                }
            });
        }
        start.store(true, std::memory_order_release);
        for (auto& t : workers) t.join();
        REQUIRE_FALSE(timeout.load());
        std::vector<uint64_t> merged;
        for (auto& values : results) merged.insert(merged.end(), values.begin(), values.end());
        require_exact(std::move(merged), producers * per);
        REQUIRE(q.empty());
        REQUIRE_FALSE(q.try_pop().has_value());
    }

    struct Operation {
        bool push{};
        int value{};
        std::optional<int> result;
        uint64_t begin{};
        uint64_t end{};
    };

    bool linearizable(const std::array<Operation, 12>& history, uint32_t used, std::deque<int> model) {
        if (used == (uint32_t{1} << history.size()) - 1) return true;
        for (uint64_t i = 0; i < history.size(); ++i) {
            if (used & (uint32_t{1} << i)) continue;
            bool eligible = true;
            for (uint64_t j = 0; j < history.size(); ++j) {
                if (!(used & (uint32_t{1} << j)) && history[j].end < history[i].begin) {
                    eligible = false;
                    break;
                }
            }
            if (!eligible) continue;
            auto next = model;
            const auto& op = history[i];
            if (op.push) next.push_back(op.value);
            else if (next.empty()) {
                if (op.result) continue;
            }
            else {
                if (!op.result || *op.result != next.back()) continue;
                next.pop_back();
            }
            if (linearizable(history, used | (uint32_t{1} << i), std::move(next))) return true;
        }
        return false;
    }
}

TEST_CASE("ConcurrentStack initial state and repeated empty pops", "[ConcurrentStack][containers]") {
    ConcurrentStack<int> q;
    REQUIRE(q.empty());
    for (int i = 0; i < 128; ++i) REQUIRE_FALSE(q.try_pop().has_value());
    q.clear();
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack copy move and emplace", "[ConcurrentStack][containers]") {
    ConcurrentStack<std::string> q;
    std::string text = "copy";
    q.push(text);
    q.push(std::string("move"));
    q.emplace(5, 'x');
    REQUIRE(text == "copy");
    for (const auto& expected : (std::array<std::string, 3>{"xxxxx", "move", "copy"})) {
        auto v = q.try_pop();
        REQUIRE(v.has_value());
        REQUIRE(*v == expected);
    }
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack single item cycles", "[ConcurrentStack][containers]") {
    ConcurrentStack<uint64_t> q;
    for (uint64_t i = 0; i < 4096; ++i) {
        q.push(i);
        REQUIRE_FALSE(q.empty());
        auto v = q.try_pop();
        REQUIRE(v.has_value());
        REQUIRE(*v == i);
        REQUIRE(q.empty());
    }
}

TEST_CASE("ConcurrentStack ordered bulk extraction", "[ConcurrentStack][containers]") {
    Buffer q;
    constexpr uint64_t n = 8192;
    for (uint64_t i = 0; i < n; ++i) q.push(i);
    auto values = drain(q);
    REQUIRE(values.size() == n);
    for (uint64_t i = 0; i < n; ++i) REQUIRE(values[i] == n - 1 - i);
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack random sequential reference model", "[ConcurrentStack][containers]") {
    ConcurrentStack<int> q;
    std::deque<int> model;
    std::mt19937 rng(0x1934u);
    for (int i = 0; i < 25000; ++i) {
        switch (rng() % 16) {
            case 0: q.clear(); model.clear(); break;
            case 1: case 2: case 3: case 4: case 5: case 6:
                if (auto v = q.try_pop()) {
                    REQUIRE_FALSE(model.empty());
                    REQUIRE(*v == model.back());
                    model.pop_back();
                } else REQUIRE(model.empty());
                break;
            default: q.push(i); model.push_back(i); break;
        }
        REQUIRE(q.empty() == model.empty());
        REQUIRE(q.size() == model.size());
    }
}

TEST_CASE("ConcurrentStack move only values", "[ConcurrentStack][containers]") {
    ConcurrentStack<std::unique_ptr<int>> q;
    auto p = std::make_unique<int>(37);
    q.push(std::move(p));
    REQUIRE_FALSE(p);
    auto result = q.try_pop();
    REQUIRE(result.has_value());
    REQUIRE(*result);
    REQUIRE(**result == 37);
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack object lifetime clear and destructor", "[ConcurrentStack][containers]") {
    REQUIRE(Lifetime::live.load() == 0);
    {
        ConcurrentStack<Lifetime> q;
        for (int i = 0; i < 512; ++i) q.emplace(i);
        for (int i = 0; i < 256; ++i) REQUIRE(q.try_pop().has_value());
        q.clear();
        REQUIRE(Lifetime::live.load() == 0);
        REQUIRE(q.empty());
        q.clear();
        for (int i = 0; i < 128; ++i) q.emplace(i);
    }
    REQUIRE(Lifetime::live.load() == 0);
}

TEST_CASE("ConcurrentStack overaligned values", "[ConcurrentStack][containers]") {
    ConcurrentStack<Aligned> q;
    for (uint64_t i = 0; i < 64; ++i) q.emplace(i);
    for (uint64_t i = 0; i < 64; ++i) {
        auto v = q.try_pop();
        REQUIRE(v.has_value());
        REQUIRE(v->aligned);
        REQUIRE(v->value == 63 - i);
    }
}

TEST_CASE("ConcurrentStack failed construction leaves container usable", "[ConcurrentStack][containers]") {
    ConcurrentStack<Throwing> q;
    q.emplace(1);
    Throwing::fail_construct = true;
    bool threw = false;
    try { q.emplace(2); } catch (const std::runtime_error&) { threw = true; }
    Throwing::fail_construct = false;
    REQUIRE(threw);
    auto v = q.try_pop();
    REQUIRE(v.has_value());
    REQUIRE(v->value == 1);
    REQUIRE(q.empty());
    q.emplace(3);
    REQUIRE(q.try_pop()->value == 3);
}

TEST_CASE("ConcurrentStack failed extraction leaves container usable", "[ConcurrentStack][containers]") {
    ConcurrentStack<Throwing> q;
    q.emplace(1);
    Throwing::fail_move = true;
    bool threw = false;
    try { static_cast<void>(q.try_pop()); } catch (const std::runtime_error&) { threw = true; }
    Throwing::fail_move = false;
    REQUIRE(threw);
    REQUIRE_FALSE(q.empty());
    REQUIRE(q.try_pop()->value == 1);
    q.clear();
    q.emplace(2);
    REQUIRE(q.try_pop()->value == 2);
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack clear and reuse across many cycles", "[ConcurrentStack][containers]") {
    Buffer q;
    for (uint64_t round = 0; round < 128; ++round) {
        for (uint64_t i = 0; i < 64; ++i) q.emplace(i);
        for (uint64_t i = 0; i < 17; ++i) REQUIRE(q.try_pop().has_value());
        q.clear();
        REQUIRE(q.empty());
        REQUIRE_FALSE(q.try_pop().has_value());
        q.push(round);
        REQUIRE(q.try_pop() == round);
    }
}

TEST_CASE("ConcurrentStack many producers exact contents", "[ConcurrentStack][containers]") {
    Buffer q;
    constexpr uint64_t threads = 16, per = 1024;
    std::vector<std::thread> workers;
    for (uint64_t t = 0; t < threads; ++t)
        workers.emplace_back([&, t] { for (uint64_t i = 0; i < per; ++i) q.push(t * per + i); });
    for (auto& t : workers) t.join();
    REQUIRE(q.size() == threads * per);
    require_exact(drain(q), threads * per);
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack many consumers exact contents", "[ConcurrentStack][containers]") {
    Buffer q;
    constexpr uint64_t threads = 16, n = 16384;
    for (uint64_t i = 0; i < n; ++i) q.push(i);
    std::vector<std::vector<uint64_t>> values(threads);
    std::vector<std::thread> workers;
    for (uint64_t t = 0; t < threads; ++t)
        workers.emplace_back([&, t] { while (auto v = q.try_pop()) values[t].push_back(*v); });
    for (auto& t : workers) t.join();
    std::vector<uint64_t> merged;
    for (auto& v : values) merged.insert(merged.end(), v.begin(), v.end());
    require_exact(std::move(merged), n);
    REQUIRE(q.empty());
}

TEST_CASE("ConcurrentStack mixed 1 producers 1 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(1, 1, 10000);
}

TEST_CASE("ConcurrentStack mixed 8 producers 1 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(8, 1, 2048);
}

TEST_CASE("ConcurrentStack mixed 1 producers 8 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(1, 8, 16000);
}

TEST_CASE("ConcurrentStack mixed 8 producers 8 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(8, 8, 2048);
}

TEST_CASE("ConcurrentStack mixed 32 producers 32 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(32, 32, 256);
}

TEST_CASE("ConcurrentStack mixed 2 producers 16 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(2, 16, 4096);
}

TEST_CASE("ConcurrentStack mixed 16 producers 2 consumers", "[ConcurrentStack][containers]") {
    parallel_push_pop(16, 2, 512);
}

TEST_CASE("ConcurrentStack per producer order after concurrent publication", "[ConcurrentStack][containers]") {
    Buffer q;
    constexpr uint64_t n = 1024, producers = 8;
    std::vector<std::thread> workers;
    for (uint64_t p = 0; p < producers; ++p)
        workers.emplace_back([&, p] { for (uint64_t i = 0; i < n; ++i) q.push(p * n + i); });
    for (auto& t : workers) t.join();
    std::array<uint64_t, producers> expected;
    expected.fill(n - 1);
    auto values = drain(q);
    REQUIRE(values.size() == n * producers);
    for (auto v : values) {
        REQUIRE(v < n * producers);
        auto p = v / n;
        REQUIRE(v % n == expected[p]);
        --expected[p];
    }
}

TEST_CASE("ConcurrentStack payload publication across threads", "[ConcurrentStack][containers]") {
    ConcurrentStack<Payload> q;
    constexpr uint64_t n = 12000;
    std::atomic<bool> done{};
    std::atomic<bool> good{true};
    std::vector<uint64_t> received;
    std::thread producer([&] {
        for (uint64_t i = 0; i < n; ++i) q.emplace(i);
        done.store(true, std::memory_order_release);
    });
    std::thread consumer([&] {
        auto deadline = std::chrono::steady_clock::now() + 30s;
        while (std::chrono::steady_clock::now() < deadline) {
            bool finished = done.load(std::memory_order_acquire);
            if (auto value = q.try_pop()) {
                if (!value->valid()) good.store(false);
                received.push_back(value->id);
                if (received.size() > n) { good.store(false); return; }
            } else if (finished) return;
            else std::this_thread::yield();
        }
        good.store(false);
    });
    producer.join();
    consumer.join();
    REQUIRE(good.load());
    require_exact(std::move(received), n);
}

TEST_CASE("ConcurrentStack bounded concurrent histories are linearizable", "[ConcurrentStack][containers]") {
    for (uint64_t round = 0; round < 64; ++round) {
        ConcurrentStack<int> q;
        std::array<Operation, 12> history{};
        std::atomic<uint64_t> clock{};
        std::atomic<bool> start{};
        std::array<std::thread, 3> workers;
        for (uint64_t t = 0; t < workers.size(); ++t) {
            workers[t] = std::thread([&, t] {
                while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
                for (uint64_t i = 0; i < 4; ++i) {
                    auto& op = history[t * 4 + i];
                    op.push = (round + t + i) % 3 != 0;
                    op.value = static_cast<int>(t * 4 + i);
                    op.begin = clock.fetch_add(1);
                    if (op.push) q.push(op.value);
                    else op.result = q.try_pop();
                    op.end = clock.fetch_add(1);
                    std::this_thread::yield();
                }
            });
        }
        start.store(true, std::memory_order_release);
        for (auto& t : workers) t.join();
        REQUIRE(linearizable(history, 0, {}));
    }
}

TEST_CASE("ConcurrentStack independent instances under contention", "[ConcurrentStack][containers]") {
    Buffer a, b;
    constexpr uint64_t n = 3000;
    std::array<std::thread, 8> workers;
    for (uint64_t t = 0; t < workers.size(); ++t) {
        workers[t] = std::thread([&, t] {
            for (uint64_t i = 0; i < n; ++i) {
                a.push(t * n + i);
                b.push(t * n + i);
                if (i % 13 == 0) std::this_thread::yield();
            }
        });
    }
    for (auto& t : workers) t.join();
    require_exact(drain(a), n * workers.size());
    require_exact(drain(b), n * workers.size());
}

TEST_CASE("ConcurrentStack size tracks exact quiescent state", "[ConcurrentStack][containers]") {
    ConcurrentStack<int> q;
    const auto& view = q;
    for (uint64_t i = 0; i < 2048; ++i) {
        q.emplace(static_cast<int>(i));
        REQUIRE(view.size() == i + 1);
    }
    for (uint64_t i = 2048; i > 0; --i) {
        REQUIRE(q.try_pop().has_value());
        REQUIRE(view.size() == i - 1);
    }
    REQUIRE(view.empty());
}
