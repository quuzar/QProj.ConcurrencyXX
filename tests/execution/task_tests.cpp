#include <catch2/catch_test_macros.hpp>
#include <execution/Task.hpp>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

using QProj::Concurrency::Task;

static_assert(!std::is_copy_constructible_v<Task>);
static_assert(!std::is_copy_assignable_v<Task>);
static_assert(std::is_nothrow_move_constructible_v<Task>);
static_assert(std::is_nothrow_move_assignable_v<Task>);
static_assert(noexcept(Task{}));
static_assert(noexcept(std::declval<const Task&>().operator bool()));
static_assert(noexcept(std::declval<Task&>().reset()));

namespace {
    struct Counter {
        int* value;
        void operator()() { ++*value; }
    };

    struct ThrowOnCopy {
        ThrowOnCopy() = default;
        ThrowOnCopy(const ThrowOnCopy&) { throw std::runtime_error("copy"); }
        ThrowOnCopy(ThrowOnCopy&&) = default;
        void operator()() {}
    };
}

TEST_CASE("Task default state and reset", "[task]") {
    Task task;
    REQUIRE_FALSE(static_cast<bool>(task));
    task.reset();
    REQUIRE_FALSE(static_cast<bool>(task));
}

TEST_CASE("Task executes callable repeatedly", "[task]") {
    int count{};
    Task task([&] { ++count; });
    REQUIRE(static_cast<bool>(task));
    for (int i = 0; i < 1000; ++i)
        task.execute();
    REQUIRE(count == 1000);
    REQUIRE(static_cast<bool>(task));
}

TEST_CASE("Task copies lvalue callable", "[task]") {
    int a{}, b{};
    Counter counter{&a};
    Task task(counter);
    counter.value = &b;
    task.execute();
    REQUIRE(a == 1);
    REQUIRE(b == 0);
}

TEST_CASE("Task supports reference wrapper", "[task]") {
    int a{}, b{};
    Counter counter{&a};
    Task task(std::ref(counter));
    counter.value = &b;
    task.execute();
    REQUIRE(a == 0);
    REQUIRE(b == 1);
}

TEST_CASE("Task stores move only callable", "[task]") {
    int result{};
    Task task([ptr = std::make_unique<int>(73), &result] { result = *ptr; });
    task.execute();
    REQUIRE(result == 73);
}

TEST_CASE("Task preserves mutable callable state", "[task]") {
    std::vector<int> values;
    Task task([n = 0, &values]() mutable { values.push_back(++n); });
    task.execute();
    task.execute();
    task.execute();
    REQUIRE((values == std::vector<int>{1, 2, 3}));
}

TEST_CASE("Task accepts function pointer", "[task]") {
    int (*fn)() = +[] { return 42; };
    Task task(fn);
    REQUIRE(static_cast<bool>(task));
    REQUIRE_NOTHROW(task.execute());
}

TEST_CASE("Task accepts packaged task", "[task]") {
    std::packaged_task<int()> source([] { return 17; });
    auto future = source.get_future();
    Task task(std::move(source));
    task.execute();
    REQUIRE(future.get() == 17);
}

TEST_CASE("Task packaged exception reaches future", "[task]") {
    std::packaged_task<void()> source([] { throw std::logic_error("task"); });
    auto future = source.get_future();
    Task task(std::move(source));
    REQUIRE_NOTHROW(task.execute());
    REQUIRE_THROWS_AS(future.get(), std::logic_error);
}

TEST_CASE("Task direct exception propagates without invalidation", "[task]") {
    int calls{};
    Task task([&] { if (++calls == 1) throw std::runtime_error("task"); });
    REQUIRE_THROWS_AS(task.execute(), std::runtime_error);
    REQUIRE(static_cast<bool>(task));
    REQUIRE_NOTHROW(task.execute());
    REQUIRE(calls == 2);
}

TEST_CASE("Task move construction transfers resources", "[task]") {
    auto owner = std::make_shared<int>(5);
    std::weak_ptr<int> weak = owner;
    int result{};
    Task first([owner, &result] { result = *owner; });
    owner.reset();
    Task second(std::move(first));
    second.execute();
    REQUIRE(result == 5);
    second.reset();
    REQUIRE(weak.expired());
}

TEST_CASE("Task move assignment releases previous callable", "[task]") {
    auto owner = std::make_shared<int>(1);
    std::weak_ptr<int> weak = owner;
    Task first([owner] {});
    owner.reset();
    int count{};
    Task second([&] { ++count; });
    first = std::move(second);
    REQUIRE(weak.expired());
    first.execute();
    REQUIRE(count == 1);
}

TEST_CASE("Task reset destroys captured resources", "[task]") {
    auto owner = std::make_shared<int>(8);
    std::weak_ptr<int> weak = owner;
    Task task([owner] {});
    owner.reset();
    REQUIRE_FALSE(weak.expired());
    task.reset();
    REQUIRE(weak.expired());
    REQUIRE_FALSE(static_cast<bool>(task));
    task.reset();
}

TEST_CASE("Task destructor releases captured resources", "[task]") {
    std::weak_ptr<int> weak;
    {
        auto ptr = std::make_shared<int>(8);
        weak = ptr;
        Task task([ptr = std::move(ptr)] {});
        REQUIRE_FALSE(weak.expired());
    }
    REQUIRE(weak.expired());
}

TEST_CASE("Task construction propagates callable copy exception", "[task]") {
    ThrowOnCopy source;
    REQUIRE_THROWS_AS(Task(source), std::runtime_error);
}

TEST_CASE("Task can be reused after reset", "[task]") {
    Task task;
    int count{};
    for (int i = 0; i < 1000; ++i) {
        task = Task([&] { ++count; });
        task.execute();
        task.reset();
        REQUIRE_FALSE(static_cast<bool>(task));
    }
    REQUIRE(count == 1000);
}

TEST_CASE("Task survives vector relocation", "[task]") {
    std::vector<Task> tasks;
    int sum{};
    for (int i = 1; i <= 1024; ++i)
        tasks.emplace_back([ptr = std::make_unique<int>(i), &sum] { sum += *ptr; });
    for (auto& task : tasks)
        task.execute();
    REQUIRE(sum == 1024 * 1025 / 2);
}
