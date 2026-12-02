#include <catch2/catch_test_macros.hpp>
#include <execution/ThreadPool.hpp>
#include <atomic>
#include <array>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

using QProj::Concurrency::ThreadPool;
using namespace std::chrono_literals;

static_assert(!std::is_copy_constructible_v<ThreadPool>);
static_assert(!std::is_move_constructible_v<ThreadPool>);
static_assert(!std::is_copy_assignable_v<ThreadPool>);
static_assert(!std::is_move_assignable_v<ThreadPool>);

namespace {
    struct PoolObject {
        int value{};
        int add(int n) { return value += n; }
    };

    struct PoolThrowOnCopy {
        PoolThrowOnCopy() = default;
        PoolThrowOnCopy(const PoolThrowOnCopy&) { throw std::logic_error("copy"); }
        PoolThrowOnCopy(PoolThrowOnCopy&&) = default;
        void operator()() {}
    };
}

TEST_CASE("ThreadPool explicit size", "[thread_pool]") {
    ThreadPool pool(4);
    REQUIRE(pool.size() == 4);
    REQUIRE(pool.pending() == 0);
    REQUIRE_FALSE(pool.is_closed());
}

TEST_CASE("ThreadPool zero workers falls back to one", "[thread_pool]") {
    ThreadPool pool(0);
    REQUIRE(pool.size() == 1);
    REQUIRE(pool.submit([] { return 42; }).get() == 42);
}

TEST_CASE("ThreadPool returns typed future", "[thread_pool]") {
    ThreadPool pool(2);
    auto future = pool.submit([](int a, int b) { return a * b; }, 6, 7);
    static_assert(std::is_same_v<decltype(future), std::future<int>>);
    REQUIRE(future.get() == 42);
}

TEST_CASE("ThreadPool void task", "[thread_pool]") {
    ThreadPool pool(2);
    int result{};
    auto future = pool.submit([&] { result = 12; });
    static_assert(std::is_same_v<decltype(future), std::future<void>>);
    future.get();
    REQUIRE(result == 12);
}

TEST_CASE("ThreadPool returns reference", "[thread_pool]") {
    int value = 4;
    ThreadPool pool(2);
    auto future = pool.submit([&]() -> int& { return value; });
    static_assert(std::is_same_v<decltype(future), std::future<int&>>);
    future.get() = 15;
    REQUIRE(value == 15);
}

TEST_CASE("ThreadPool move only callable", "[thread_pool]") {
    ThreadPool pool(2);
    REQUIRE(pool.submit([ptr = std::make_unique<int>(11)] { return *ptr; }).get() == 11);
}

TEST_CASE("ThreadPool move only argument and result", "[thread_pool]") {
    ThreadPool pool(2);
    auto future = pool.submit([](std::unique_ptr<int> ptr) { ++*ptr; return ptr; }, std::make_unique<int>(9));
    auto value = future.get();
    REQUIRE(*value == 10);
}

TEST_CASE("ThreadPool invokes member function", "[thread_pool]") {
    PoolObject object;
    ThreadPool pool(2);
    auto future = pool.submit(&PoolObject::add, &object, 5);
    REQUIRE(future.get() == 5);
    REQUIRE(object.value == 5);
}

TEST_CASE("ThreadPool reference arguments", "[thread_pool]") {
    int value = 1;
    ThreadPool pool(2);
    pool.submit([](int& n) { n += 9; }, std::ref(value)).get();
    REQUIRE(value == 10);
}

TEST_CASE("ThreadPool copies lvalue arguments before execution", "[thread_pool]") {
    ThreadPool pool(1);
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto blocker = pool.submit([gate] { gate.wait(); });
    int value = 4;
    auto result = pool.submit([](int n) { return n; }, value);
    value = 99;
    release.set_value();
    blocker.get();
    REQUIRE(result.get() == 4);
}

TEST_CASE("ThreadPool forwards user exceptions and survives", "[thread_pool]") {
    ThreadPool pool(1);
    auto failure = pool.submit([]() -> int { throw std::domain_error("failure"); });
    REQUIRE_THROWS_AS(failure.get(), std::domain_error);
    REQUIRE(pool.submit([] { return 23; }).get() == 23);
}

TEST_CASE("ThreadPool callable copy failure does not enqueue", "[thread_pool]") {
    ThreadPool pool(1);
    PoolThrowOnCopy source;
    REQUIRE_THROWS_AS(pool.submit(source), std::logic_error);
    REQUIRE(pool.pending() == 0);
    REQUIRE(pool.submit([] { return 1; }).get() == 1);
}

TEST_CASE("ThreadPool pending excludes running task", "[thread_pool]") {
    ThreadPool pool(1);
    std::promise<void> entered, release;
    auto started = entered.get_future();
    auto gate = release.get_future().share();
    auto running = pool.submit([&entered, gate] { entered.set_value(); gate.wait(); });
    started.wait();
    std::vector<std::future<int>> futures;
    for (int i = 0; i < 128; ++i) futures.push_back(pool.submit([i] { return i; }));
    auto count = pool.pending();
    release.set_value();
    running.get();
    pool.shutdown();
    REQUIRE(count == 128);
    REQUIRE(pool.pending() == 0);
    for (int i = 0; i < 128; ++i) REQUIRE(futures[i].get() == i);
}

TEST_CASE("ThreadPool one worker executes in FIFO order", "[thread_pool]") {
    std::vector<int> order;
    ThreadPool pool(1);
    for (int i = 0; i < 2048; ++i) pool.submit([&, i] { order.push_back(i); });
    pool.shutdown();
    REQUIRE(order.size() == 2048);
    for (int i = 0; i < 2048; ++i) REQUIRE(order[i] == i);
}

TEST_CASE("ThreadPool shutdown drains and rejects", "[thread_pool]") {
    ThreadPool pool(8);
    std::vector<std::future<int>> futures;
    for (int i = 0; i < 2048; ++i) futures.push_back(pool.submit([i] { return i * 2; }));
    pool.shutdown();
    pool.shutdown();
    REQUIRE(pool.is_closed());
    REQUIRE(pool.pending() == 0);
    REQUIRE(pool.size() == 8);
    REQUIRE_THROWS_AS(pool.submit([] {}), std::runtime_error);
    for (int i = 0; i < 2048; ++i) {
        REQUIRE(futures[i].wait_for(0s) == std::future_status::ready);
        REQUIRE(futures[i].get() == i * 2);
    }
}

TEST_CASE("ThreadPool destructor drains without retained futures", "[thread_pool]") {
    std::atomic<int> count{};
    {
        ThreadPool pool(8);
        for (int i = 0; i < 4096; ++i) pool.submit([&] { count.fetch_add(1); });
    }
    REQUIRE(count.load() == 4096);
}

TEST_CASE("ThreadPool future survives pool lifetime", "[thread_pool]") {
    std::future<std::unique_ptr<int>> future;
    {
        ThreadPool pool(2);
        future = pool.submit([] { return std::make_unique<int>(73); });
    }
    REQUIRE(future.wait_for(0s) == std::future_status::ready);
    REQUIRE(*future.get() == 73);
}

TEST_CASE("ThreadPool workers execute concurrently", "[thread_pool][stress]") {
    constexpr int count = 8;
    ThreadPool pool(count);
    std::promise<void> release;
    auto gate = release.get_future().share();
    std::atomic<int> started{};
    std::vector<std::future<void>> futures;
    for (int i = 0; i < count; ++i) futures.push_back(pool.submit([&, gate] { started.fetch_add(1); gate.wait(); }));
    auto deadline = std::chrono::steady_clock::now() + 5s;
    while (started.load() != count && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    auto concurrent = started.load();
    release.set_value();
    for (auto& future : futures) future.get();
    REQUIRE(concurrent == count);
}

TEST_CASE("ThreadPool concurrent submissions execute exactly once", "[thread_pool][stress]") {
    constexpr int count = 16, per = 512, total = count * per;
    ThreadPool pool(16);
    std::vector<std::atomic<int>> seen(total);
    std::vector<std::future<int>> futures(total);
    std::vector<std::jthread> producers;
    for (int i = 0; i < count; ++i) producers.emplace_back([&, i] {
        for (int j = 0; j < per; ++j) {
            auto id = i * per + j;
            futures[id] = pool.submit([&, id] { seen[id].fetch_add(1); return id; });
        }
    });
    producers.clear();
    pool.shutdown();
    for (int i = 0; i < total; ++i) {
        REQUIRE(futures[i].get() == i);
        REQUIRE(seen[i].load() == 1);
    }
}

TEST_CASE("ThreadPool racing shutdown preserves accepted submissions", "[thread_pool][stress]") {
    constexpr int count = 8, per = 512, total = count * per;
    ThreadPool pool(8);
    std::vector<std::atomic<int>> seen(total);
    std::vector<std::future<int>> futures(total);
    std::atomic<int> attempted{}, rejected{}, unexpected{};
    std::vector<std::jthread> producers;
    for (int i = 0; i < count; ++i) producers.emplace_back([&, i] {
        for (int j = 0; j < per; ++j) {
            auto id = i * per + j;
            try { futures[id] = pool.submit([&, id] { seen[id].fetch_add(1); return id; }); }
            catch (const std::runtime_error&) { rejected.fetch_add(1); }
            catch (...) { unexpected.fetch_add(1); }
            attempted.fetch_add(1);
        }
    });
    while (attempted.load() < 128) std::this_thread::yield();
    pool.shutdown();
    producers.clear();
    int accepted{};
    for (int i = 0; i < total; ++i) {
        if (futures[i].valid()) {
            ++accepted;
            REQUIRE(futures[i].get() == i);
            REQUIRE(seen[i].load() == 1);
        } else REQUIRE(seen[i].load() == 0);
    }
    REQUIRE(unexpected.load() == 0);
    REQUIRE(accepted + rejected.load() == total);
    REQUIRE(pool.pending() == 0);
}

TEST_CASE("ThreadPool tasks can submit without waiting on same pool", "[thread_pool]") {
    ThreadPool pool(1);
    auto outer = pool.submit([&] { return pool.submit([] { return 101; }); });
    auto inner = outer.get();
    REQUIRE(inner.get() == 101);
}

TEST_CASE("ThreadPool repeated idle and wake cycles", "[thread_pool]") {
    ThreadPool pool(4);
    for (int i = 0; i < 256; ++i) REQUIRE(pool.submit([i] { return i; }).get() == i);
}

TEST_CASE("ThreadPool repeated construction and destruction", "[thread_pool]") {
    for (int i = 0; i < 32; ++i) {
        ThreadPool pool(2);
        REQUIRE(pool.submit([i] { return i; }).get() == i);
    }
}
