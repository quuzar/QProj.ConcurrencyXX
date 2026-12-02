#include <catch2/catch_test_macros.hpp>
#include <execution/TaskGroup.hpp>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <vector>

using QProj::Concurrency::TaskGroup;
using QProj::Concurrency::ThreadPool;
using namespace std::chrono_literals;

static_assert(!std::is_copy_constructible_v<TaskGroup>);
static_assert(!std::is_move_constructible_v<TaskGroup>);
static_assert(!std::is_copy_assignable_v<TaskGroup>);
static_assert(!std::is_move_assignable_v<TaskGroup>);
static_assert(noexcept(std::declval<const TaskGroup&>().wait()));

namespace {
    struct GroupThrowOnCopy {
        GroupThrowOnCopy() = default;
        GroupThrowOnCopy(const GroupThrowOnCopy&) { throw std::logic_error("copy"); }
        GroupThrowOnCopy(GroupThrowOnCopy&&) = default;
        void operator()() {}
    };
}

TEST_CASE("TaskGroup initial state and repeated wait", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    REQUIRE(group.empty());
    REQUIRE(group.pending() == 0);
    group.wait();
    group.wait();
    REQUIRE_FALSE(pool.is_closed());
}

TEST_CASE("TaskGroup typed result and ready after wait", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    auto future = group.submit([](int n) { return n * 2; }, 21);
    static_assert(std::is_same_v<decltype(future), std::future<int>>);
    group.wait();
    REQUIRE(future.wait_for(0s) == std::future_status::ready);
    REQUIRE(future.get() == 42);
    REQUIRE(group.empty());
}

TEST_CASE("TaskGroup void result and memory visibility", "[task_group]") {
    std::vector<int> values(4096);
    ThreadPool pool(8);
    TaskGroup group(pool);
    for (int i = 0; i < 4096; ++i) group.submit([&, i] { values[i] = i + 1; });
    group.wait();
    for (int i = 0; i < 4096; ++i) REQUIRE(values[i] == i + 1);
}

TEST_CASE("TaskGroup move only callable and argument", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    auto future = group.submit([ptr = std::make_unique<int>(11)](std::unique_ptr<int> arg) { return *ptr + *arg; }, std::make_unique<int>(31));
    group.wait();
    REQUIRE(future.get() == 42);
}

TEST_CASE("TaskGroup reference argument and return", "[task_group]") {
    int value{};
    ThreadPool pool(2);
    TaskGroup group(pool);
    auto future = group.submit([](int& n) -> int& { n = 10; return n; }, std::ref(value));
    group.wait();
    REQUIRE(value == 10);
    future.get() = 12;
    REQUIRE(value == 12);
}

TEST_CASE("TaskGroup exception decrements pending", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    auto future = group.submit([]() -> int { throw std::domain_error("failure"); });
    group.wait();
    REQUIRE(group.empty());
    REQUIRE(future.wait_for(0s) == std::future_status::ready);
    REQUIRE_THROWS_AS(future.get(), std::domain_error);
    REQUIRE(group.submit([] { return 42; }).get() == 42);
    group.wait();
}

TEST_CASE("TaskGroup callable construction failure leaves counter unchanged", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    GroupThrowOnCopy source;
    REQUIRE_THROWS_AS(group.submit(source), std::logic_error);
    REQUIRE(group.pending() == 0);
    group.wait();
}

TEST_CASE("TaskGroup closed pool rejection rolls back counter", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    pool.shutdown();
    for (int i = 0; i < 256; ++i) REQUIRE_THROWS_AS(group.submit([] {}), std::runtime_error);
    REQUIRE(group.empty());
    group.wait();
}

TEST_CASE("TaskGroup pending includes running and queued tasks", "[task_group]") {
    ThreadPool pool(1);
    TaskGroup group(pool);
    std::promise<void> entered, release;
    auto started = entered.get_future();
    auto gate = release.get_future().share();
    auto first = group.submit([&entered, gate] { entered.set_value(); gate.wait(); });
    started.wait();
    for (int i = 0; i < 64; ++i) group.submit([] {});
    auto count = group.pending();
    auto queue_count = pool.pending();
    release.set_value();
    first.get();
    group.wait();
    REQUIRE(count == 65);
    REQUIRE(queue_count == 64);
    REQUIRE(group.empty());
}

TEST_CASE("TaskGroup waits independently of another group", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup a(pool), b(pool);
    std::promise<void> entered, release;
    auto started = entered.get_future();
    auto gate = release.get_future().share();
    auto blocked = b.submit([&entered, gate] { entered.set_value(); gate.wait(); });
    started.wait();
    auto result = a.submit([] { return 19; });
    auto waiter = std::async(std::launch::async, [&] { a.wait(); });
    auto status = waiter.wait_for(5s);
    auto other_pending = b.pending();
    release.set_value();
    blocked.get();
    waiter.get();
    b.wait();
    REQUIRE(status == std::future_status::ready);
    REQUIRE(other_pending == 1);
    REQUIRE(result.get() == 19);
    REQUIRE(a.empty());
    REQUIRE(b.empty());
}

TEST_CASE("TaskGroup wait blocks until task completes", "[task_group]") {
    ThreadPool pool(2);
    TaskGroup group(pool);
    std::promise<void> entered, release, waiting;
    auto started = entered.get_future();
    auto waiter_started = waiting.get_future();
    auto gate = release.get_future().share();
    auto future = group.submit([&entered, gate] { entered.set_value(); gate.wait(); });
    started.wait();
    auto waiter = std::async(std::launch::async, [&] { waiting.set_value(); group.wait(); });
    waiter_started.wait();
    auto before = waiter.wait_for(20ms);
    release.set_value();
    waiter.get();
    REQUIRE(before == std::future_status::timeout);
    REQUIRE(group.empty());
    REQUIRE(future.wait_for(0s) == std::future_status::ready);
}

TEST_CASE("TaskGroup wakes multiple waiters", "[task_group][stress]") {
    ThreadPool pool(4);
    TaskGroup group(pool);
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto future = group.submit([gate] { gate.wait(); });
    std::atomic<int> entered{}, done{};
    std::vector<std::jthread> waiters;
    for (int i = 0; i < 32; ++i) waiters.emplace_back([&] { entered.fetch_add(1); group.wait(); done.fetch_add(1); });
    while (entered.load() != 32) std::this_thread::yield();
    auto early = done.load();
    release.set_value();
    waiters.clear();
    REQUIRE(early == 0);
    REQUIRE(done.load() == 32);
    REQUIRE(group.empty());
    future.get();
}

TEST_CASE("TaskGroup destructor waits and keeps pool open", "[task_group]") {
    std::atomic<int> count{};
    ThreadPool pool(8);
    {
        TaskGroup group(pool);
        for (int i = 0; i < 4096; ++i) group.submit([&] { count.fetch_add(1); });
    }
    REQUIRE(count.load() == 4096);
    REQUIRE_FALSE(pool.is_closed());
    REQUIRE(pool.submit([] { return 3; }).get() == 3);
}

TEST_CASE("TaskGroup futures outlive group", "[task_group]") {
    ThreadPool pool(2);
    std::future<int> future;
    {
        TaskGroup group(pool);
        future = group.submit([] { return 77; });
    }
    REQUIRE(future.wait_for(0s) == std::future_status::ready);
    REQUIRE(future.get() == 77);
}

TEST_CASE("TaskGroup repeated batches", "[task_group][stress]") {
    ThreadPool pool(8);
    TaskGroup group(pool);
    std::atomic<int> count{};
    for (int round = 0; round < 64; ++round) {
        for (int i = 0; i < 128; ++i) group.submit([&] { count.fetch_add(1); });
        group.wait();
        REQUIRE(group.pending() == 0);
        REQUIRE(count.load() == (round + 1) * 128);
    }
}

TEST_CASE("TaskGroup concurrent submitters preserve every task", "[task_group][stress]") {
    constexpr int count = 16, per = 512, total = count * per;
    ThreadPool pool(16);
    TaskGroup group(pool);
    std::vector<std::atomic<int>> seen(total);
    std::vector<std::future<int>> futures(total);
    std::vector<std::jthread> producers;
    for (int i = 0; i < count; ++i) producers.emplace_back([&, i] {
        for (int j = 0; j < per; ++j) {
            auto id = i * per + j;
            futures[id] = group.submit([&, id] { seen[id].fetch_add(1); return id; });
        }
    });
    producers.clear();
    group.wait();
    REQUIRE(group.empty());
    for (int i = 0; i < total; ++i) {
        REQUIRE(futures[i].wait_for(0s) == std::future_status::ready);
        REQUIRE(futures[i].get() == i);
        REQUIRE(seen[i].load() == 1);
    }
}

TEST_CASE("TaskGroup concurrent submission during wait", "[task_group][stress]") {
    ThreadPool pool(8);
    TaskGroup group(pool);
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto blocker = group.submit([gate] { gate.wait(); });
    std::atomic<int> count{};
    auto waiter = std::async(std::launch::async, [&] { group.wait(); });
    std::vector<std::jthread> producers;
    for (int i = 0; i < 8; ++i) producers.emplace_back([&] { for (int j = 0; j < 256; ++j) group.submit([&] { count.fetch_add(1); }); });
    producers.clear();
    release.set_value();
    waiter.get();
    blocker.get();
    REQUIRE(count.load() == 2048);
    REQUIRE(group.empty());
}

TEST_CASE("TaskGroup mixed successful and throwing tasks", "[task_group][stress]") {
    ThreadPool pool(8);
    TaskGroup group(pool);
    std::vector<std::future<int>> futures;
    for (int i = 0; i < 2048; ++i) futures.push_back(group.submit([i] { if (i % 3 == 0) throw std::logic_error("failure"); return i; }));
    group.wait();
    REQUIRE(group.pending() == 0);
    for (int i = 0; i < 2048; ++i) {
        REQUIRE(futures[i].wait_for(0s) == std::future_status::ready);
        if (i % 3 == 0) { REQUIRE_THROWS_AS(futures[i].get(), std::logic_error); }
        else { REQUIRE(futures[i].get() == i); }
    }
}

TEST_CASE("TaskGroup shutdown race restores rejected reservations", "[task_group][stress]") {
    constexpr int count = 8, per = 256, total = count * per;
    ThreadPool pool(8);
    TaskGroup group(pool);
    std::vector<std::atomic<int>> seen(total);
    std::vector<std::future<int>> futures(total);
    std::atomic<int> attempted{}, rejected{}, unexpected{};
    std::vector<std::jthread> producers;
    for (int i = 0; i < count; ++i) producers.emplace_back([&, i] {
        for (int j = 0; j < per; ++j) {
            auto id = i * per + j;
            try { futures[id] = group.submit([&, id] { seen[id].fetch_add(1); return id; }); }
            catch (const std::runtime_error&) { rejected.fetch_add(1); }
            catch (...) { unexpected.fetch_add(1); }
            attempted.fetch_add(1);
        }
    });
    while (attempted.load() < 128) std::this_thread::yield();
    pool.shutdown();
    producers.clear();
    group.wait();
    REQUIRE(group.empty());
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
}

TEST_CASE("TaskGroup tasks can submit child tasks without waiting", "[task_group]") {
    ThreadPool pool(1);
    TaskGroup group(pool);
    std::atomic<int> count{};
    auto parent = group.submit([&] { group.submit([&] { count.fetch_add(1); }); count.fetch_add(1); });
    group.wait();
    parent.get();
    REQUIRE(count.load() == 2);
    REQUIRE(group.empty());
}

TEST_CASE("TaskGroup repeated destruction at final completion", "[task_group][stress]") {
    ThreadPool pool(4);
    for (int i = 0; i < 1024; ++i) {
        TaskGroup group(pool);
        auto future = group.submit([i] { return i; });
        group.wait();
        REQUIRE(future.get() == i);
    }
}
