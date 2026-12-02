#include <catch2/catch_test_macros.hpp>
#include <execution/TaskQueue.hpp>
#include <atomic>
#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <thread>
#include <type_traits>
#include <vector>

using QProj::Concurrency::Task;
using QProj::Concurrency::TaskQueue;
using namespace std::chrono_literals;

static_assert(!std::is_copy_constructible_v<TaskQueue>);
static_assert(!std::is_move_constructible_v<TaskQueue>);
static_assert(!std::is_copy_assignable_v<TaskQueue>);
static_assert(!std::is_move_assignable_v<TaskQueue>);

TEST_CASE("TaskQueue initial state", "[task_queue]") {
    TaskQueue queue;
    REQUIRE(queue.empty());
    REQUIRE(queue.size() == 0);
    REQUIRE_FALSE(queue.is_closed());
    REQUIRE_FALSE(queue.try_pop().has_value());
}

TEST_CASE("TaskQueue FIFO and exact size", "[task_queue]") {
    TaskQueue queue;
    std::vector<int> order;
    for (int i = 0; i < 4096; ++i) {
        REQUIRE(queue.push(Task([&, i] { order.push_back(i); })));
        REQUIRE(queue.size() == static_cast<uint64_t>(i + 1));
    }
    for (int i = 0; i < 4096; ++i) {
        auto task = queue.try_pop();
        REQUIRE(task.has_value());
        task->execute();
        REQUIRE(order.back() == i);
        REQUIRE(queue.size() == static_cast<uint64_t>(4095 - i));
    }
    REQUIRE(queue.empty());
}

TEST_CASE("TaskQueue pop does not execute task", "[task_queue]") {
    TaskQueue queue;
    int count{};
    REQUIRE(queue.push(Task([&] { ++count; })));
    auto task = queue.try_pop();
    REQUIRE(task.has_value());
    REQUIRE(count == 0);
    task->execute();
    REQUIRE(count == 1);
}

TEST_CASE("TaskQueue move only payload", "[task_queue]") {
    TaskQueue queue;
    int value{};
    REQUIRE(queue.push(Task([ptr = std::make_unique<int>(31), &value] { value = *ptr; })));
    auto task = queue.wait_pop();
    REQUIRE(task.has_value());
    task->execute();
    REQUIRE(value == 31);
}

TEST_CASE("TaskQueue close drains FIFO", "[task_queue]") {
    TaskQueue queue;
    std::vector<int> order;
    for (int i = 0; i < 100; ++i)
        REQUIRE(queue.push(Task([&, i] { order.push_back(i); })));
    queue.close();
    REQUIRE(queue.is_closed());
    REQUIRE_FALSE(queue.push(Task([] {})));
    for (int i = 0; i < 100; ++i) {
        auto task = queue.wait_pop();
        REQUIRE(task.has_value());
        task->execute();
        REQUIRE(order.back() == i);
    }
    REQUIRE_FALSE(queue.wait_pop().has_value());
    REQUIRE_FALSE(queue.try_pop().has_value());
}

TEST_CASE("TaskQueue close is idempotent", "[task_queue]") {
    TaskQueue queue;
    for (int i = 0; i < 100; ++i)
        queue.close();
    REQUIRE(queue.is_closed());
    REQUIRE_FALSE(queue.wait_pop().has_value());
}

TEST_CASE("TaskQueue clear releases resources and preserves open state", "[task_queue]") {
    TaskQueue queue;
    auto ptr = std::make_shared<int>(2);
    std::weak_ptr<int> weak = ptr;
    REQUIRE(queue.push(Task([ptr] {})));
    ptr.reset();
    queue.clear();
    REQUIRE(weak.expired());
    REQUIRE(queue.empty());
    REQUIRE_FALSE(queue.is_closed());
    REQUIRE(queue.push(Task([] {})));
    REQUIRE(queue.try_pop().has_value());
}

TEST_CASE("TaskQueue clear preserves closed state", "[task_queue]") {
    TaskQueue queue;
    REQUIRE(queue.push(Task([] {})));
    queue.close();
    queue.clear();
    REQUIRE(queue.is_closed());
    REQUIRE(queue.empty());
    REQUIRE_FALSE(queue.wait_pop().has_value());
    REQUIRE_FALSE(queue.push(Task([] {})));
}

TEST_CASE("TaskQueue rejected task releases ownership", "[task_queue]") {
    TaskQueue queue;
    queue.close();
    auto ptr = std::make_shared<int>(3);
    std::weak_ptr<int> weak = ptr;
    Task task([ptr = std::move(ptr)] {});
    REQUIRE_FALSE(queue.push(std::move(task)));
    REQUIRE(weak.expired());
}

TEST_CASE("TaskQueue clear breaks abandoned packaged promise", "[task_queue]") {
    TaskQueue queue;
    std::packaged_task<int()> task([] { return 5; });
    auto future = task.get_future();
    REQUIRE(queue.push(Task(std::move(task))));
    queue.clear();
    REQUIRE(future.wait_for(0s) == std::future_status::ready);
    REQUIRE_THROWS_AS(future.get(), std::future_error);
}

TEST_CASE("TaskQueue waiting consumer receives newly submitted task", "[task_queue]") {
    TaskQueue queue;
    std::promise<void> entered;
    auto started = entered.get_future();
    std::atomic<int> result{};
    std::jthread consumer([&] {
        entered.set_value();
        auto task = queue.wait_pop();
        if (task) task->execute();
    });
    started.wait();
    auto accepted = queue.push(Task([&] { result.store(42); }));
    queue.close();
    consumer.join();
    REQUIRE(accepted);
    REQUIRE(result.load() == 42);
}

TEST_CASE("TaskQueue close wakes all 32 consumers", "[task_queue][stress]") {
    TaskQueue queue;
    std::atomic<int> entered{}, exited{}, unexpected{};
    std::vector<std::jthread> consumers;
    for (int i = 0; i < 32; ++i)
        consumers.emplace_back([&] {
            entered.fetch_add(1);
            if (queue.wait_pop()) unexpected.fetch_add(1);
            exited.fetch_add(1);
        });
    while (entered.load() != 32) std::this_thread::yield();
    queue.close();
    consumers.clear();
    REQUIRE(exited.load() == 32);
    REQUIRE(unexpected.load() == 0);
}

TEST_CASE("TaskQueue repeated wake and idle cycles", "[task_queue]") {
    TaskQueue queue;
    std::atomic<int> completed{};
    std::jthread worker([&] { while (auto task = queue.wait_pop()) task->execute(); });
    bool ok = true;
    for (int i = 0; i < 128; ++i) {
        auto signal = std::make_shared<std::promise<void>>();
        auto future = signal->get_future();
        if (!queue.push(Task([&, signal] { completed.fetch_add(1); signal->set_value(); })) || future.wait_for(5s) != std::future_status::ready) {
            ok = false;
            break;
        }
    }
    queue.close();
    worker.join();
    REQUIRE(ok);
    REQUIRE(completed.load() == 128);
}

TEST_CASE("TaskQueue MPMC executes exactly once", "[task_queue][stress]") {
    constexpr int producers_count = 16, consumers_count = 16, per_producer = 512;
    constexpr int total = producers_count * per_producer;
    TaskQueue queue;
    std::vector<std::atomic<int>> seen(total);
    std::atomic<int> rejected{};
    std::vector<std::jthread> consumers, producers;
    for (int i = 0; i < consumers_count; ++i)
        consumers.emplace_back([&] { while (auto task = queue.wait_pop()) task->execute(); });
    for (int i = 0; i < producers_count; ++i)
        producers.emplace_back([&, i] {
            for (int j = 0; j < per_producer; ++j) {
                auto id = i * per_producer + j;
                if (!queue.push(Task([&, id] { seen[id].fetch_add(1); }))) rejected.fetch_add(1);
            }
        });
    producers.clear();
    queue.close();
    consumers.clear();
    REQUIRE(rejected.load() == 0);
    for (auto& n : seen) REQUIRE(n.load() == 1);
    REQUIRE(queue.empty());
}

TEST_CASE("TaskQueue close racing producers preserves every accepted task", "[task_queue][stress]") {
    constexpr int count = 8, per = 512, total = count * per;
    TaskQueue queue;
    std::vector<std::atomic<int>> accepted(total), executed(total);
    std::atomic<int> attempts{};
    std::vector<std::jthread> producers, consumers;
    for (int i = 0; i < 8; ++i)
        consumers.emplace_back([&] { while (auto task = queue.wait_pop()) task->execute(); });
    for (int i = 0; i < count; ++i)
        producers.emplace_back([&, i] {
            for (int j = 0; j < per; ++j) {
                auto id = i * per + j;
                accepted[id].store(queue.push(Task([&, id] { executed[id].fetch_add(1); })));
                attempts.fetch_add(1);
            }
        });
    while (attempts.load() < 128) std::this_thread::yield();
    queue.close();
    producers.clear();
    consumers.clear();
    for (int i = 0; i < total; ++i) REQUIRE(executed[i].load() == accepted[i].load());
    REQUIRE(queue.empty());
    REQUIRE(queue.is_closed());
}

TEST_CASE("TaskQueue single consumer preserves each producer order", "[task_queue][stress]") {
    constexpr int count = 8, per = 512;
    TaskQueue queue;
    std::array<int, count> next{};
    bool ordered = true;
    std::atomic<int> rejected{};
    std::jthread consumer([&] { while (auto task = queue.wait_pop()) task->execute(); });
    std::vector<std::jthread> producers;
    for (int i = 0; i < count; ++i)
        producers.emplace_back([&, i] {
            for (int j = 0; j < per; ++j)
                if (!queue.push(Task([&, i, j] { if (next[i]++ != j) ordered = false; }))) rejected.fetch_add(1);
        });
    producers.clear();
    queue.close();
    consumer.join();
    REQUIRE(ordered);
    REQUIRE(rejected.load() == 0);
    for (auto n : next) REQUIRE(n == per);
}

TEST_CASE("TaskQueue publishes non atomic payload", "[task_queue]") {
    TaskQueue queue;
    std::array<int, 1024> payload{};
    int sum{};
    std::jthread consumer([&] { if (auto task = queue.wait_pop()) task->execute(); });
    for (auto& n : payload) n = 7;
    auto accepted = queue.push(Task([&] { for (auto n : payload) sum += n; }));
    queue.close();
    consumer.join();
    REQUIRE(accepted);
    REQUIRE(sum == 7168);
}
