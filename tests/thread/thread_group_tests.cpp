#include <catch2/catch_test_macros.hpp>
#include <thread/ThreadGroup.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace QProj::Concurrency;
using namespace std::chrono_literals;

namespace {
    struct GatedWork {
        std::promise<void> release;
        std::promise<bool> completion;
        std::future<bool> result;

        GatedWork() {
            result = completion.get_future();
        }

        void create(ThreadGroup& group) {
            group.create([gate = release.get_future(), done = std::move(completion)]() mutable {
                done.set_value(gate.wait_for(5s) == std::future_status::ready);
            });
        }
    };

    struct MoveOnlyCallable {
        std::unique_ptr<uint64_t> value;
        uint64_t* result{};

        void operator()() {
            *result = *value;
        }
    };

    struct MemberTarget {
        uint64_t value{};

        void set(uint64_t a, uint64_t b) {
            value = a * b;
        }
    };

    void add_values(uint64_t& target, uint64_t a, uint64_t b) {
        target = a + b;
    }
}

static_assert(std::is_default_constructible_v<ThreadGroup>);
static_assert(!std::is_copy_constructible_v<ThreadGroup>);
static_assert(!std::is_copy_assignable_v<ThreadGroup>);
static_assert(std::is_nothrow_move_constructible_v<ThreadGroup>);
static_assert(std::is_nothrow_move_assignable_v<ThreadGroup>);
static_assert(std::is_nothrow_destructible_v<ThreadGroup>);
static_assert(std::is_same_v<decltype(std::declval<const ThreadGroup&>().size()), uint64_t>);
static_assert(std::is_same_v<decltype(std::declval<const ThreadGroup&>().empty()), bool>);
static_assert(noexcept(std::declval<const ThreadGroup&>().size()));
static_assert(noexcept(std::declval<const ThreadGroup&>().empty()));

TEST_CASE("ThreadGroup: empty group operations", "[thread][thread_group]") {
    ThreadGroup group;
    REQUIRE(group.empty());
    REQUIRE(group.size() == 0);
    group.join();
    group.detach();
    group.clear();
    group.clear();
    REQUIRE(group.empty());
    REQUIRE(group.size() == 0);
}

TEST_CASE("ThreadGroup: callable executes on another thread", "[thread][thread_group]") {
    ThreadGroup group;
    const auto caller = std::this_thread::get_id();
    std::thread::id worker;
    group.create([&] { worker = std::this_thread::get_id(); });
    group.join();
    REQUIRE(worker != std::thread::id{});
    REQUIRE(worker != caller);
    REQUIRE(group.size() == 1);
    REQUIRE_FALSE(group.empty());
}

TEST_CASE("ThreadGroup: free function and reference wrapper arguments", "[thread][thread_group]") {
    uint64_t result{};
    ThreadGroup group;
    group.create(add_values, std::ref(result), 19, 23);
    group.join();
    REQUIRE(result == 42);
}

TEST_CASE("ThreadGroup: member function invocation", "[thread][thread_group]") {
    MemberTarget first;
    MemberTarget second;
    ThreadGroup group;
    group.create(&MemberTarget::set, &first, 6, 7);
    group.create(&MemberTarget::set, std::ref(second), 8, 9);
    group.join();
    REQUIRE(first.value == 42);
    REQUIRE(second.value == 72);
}

TEST_CASE("ThreadGroup: move-only callable", "[thread][thread_group]") {
    uint64_t result{};
    ThreadGroup group;
    group.create(MoveOnlyCallable{std::make_unique<uint64_t>(42), &result});
    group.join();
    REQUIRE(result == 42);
}

TEST_CASE("ThreadGroup: move-only argument", "[thread][thread_group]") {
    uint64_t result{};
    auto value = std::make_unique<uint64_t>(123);
    ThreadGroup group;
    group.create([&](std::unique_ptr<uint64_t> v) { result = *v; }, std::move(value));
    group.join();
    REQUIRE(value == nullptr);
    REQUIRE(result == 123);
}

TEST_CASE("ThreadGroup: lvalue arguments are copied by default", "[thread][thread_group]") {
    std::string argument = "original";
    std::string result;
    std::promise<void> gate;
    ThreadGroup group;
    group.create([&result, ready = gate.get_future()](std::string value) mutable {
        ready.wait_for(5s);
        result = std::move(value);
    }, argument);
    argument = "modified";
    gate.set_value();
    group.join();
    REQUIRE(result == "original");
}

TEST_CASE("ThreadGroup: lvalue callable is copied", "[thread][thread_group]") {
    uint64_t result{};
    auto callable = [&result, value = uint64_t{41}]() mutable { result = ++value; };
    ThreadGroup group;
    group.create(callable);
    group.join();
    REQUIRE(result == 42);
    callable();
    REQUIRE(result == 42);
}

TEST_CASE("ThreadGroup: explicit reference callable retains state", "[thread][thread_group]") {
    uint64_t result{};
    auto callable = [&result, value = uint64_t{}]() mutable { result = ++value; };
    ThreadGroup group;
    group.create(std::ref(callable));
    group.join();
    group.create(std::ref(callable));
    group.join();
    REQUIRE(result == 2);
}

TEST_CASE("ThreadGroup: join publishes all worker writes", "[thread][thread_group][stress]") {
    constexpr size_t workers = 64;
    constexpr uint64_t iterations = 2000;
    std::array<uint64_t, workers> results{};
    ThreadGroup group;
    for (size_t i = 0; i < workers; ++i) {
        group.create([&, i] {
            for (uint64_t j = 1; j <= iterations; ++j)
                results[i] += j * (i + 1);
        });
    }
    REQUIRE(group.size() == workers);
    group.join();
    for (size_t i = 0; i < workers; ++i)
        REQUIRE(results[i] == iterations * (iterations + 1) / 2 * (i + 1));
    REQUIRE(group.size() == workers);
}

TEST_CASE("ThreadGroup: repeated join and detach after join", "[thread][thread_group]") {
    std::atomic<uint64_t> completed{};
    ThreadGroup group;
    for (size_t i = 0; i < 16; ++i)
        group.create([&] { completed.fetch_add(1, std::memory_order_relaxed); });
    group.join();
    group.join();
    group.detach();
    group.join();
    REQUIRE(completed.load() == 16);
    REQUIRE(group.size() == 16);
}

TEST_CASE("ThreadGroup: create after join retains previous entries", "[thread][thread_group]") {
    std::atomic<uint64_t> completed{};
    ThreadGroup group;
    for (size_t round = 0; round < 8; ++round) {
        for (size_t i = 0; i < 8; ++i)
            group.create([&] { completed.fetch_add(1, std::memory_order_relaxed); });
        group.join();
        REQUIRE(group.size() == (round + 1) * 8);
        REQUIRE(completed.load() == (round + 1) * 8);
    }
}

TEST_CASE("ThreadGroup: clear joins active threads and permits reuse", "[thread][thread_group][stress]") {
    std::atomic<uint64_t> completed{};
    ThreadGroup group;
    for (size_t round = 0; round < 20; ++round) {
        for (size_t i = 0; i < 8; ++i)
            group.create([&] { completed.fetch_add(1, std::memory_order_relaxed); });
        group.clear();
        REQUIRE(group.empty());
        REQUIRE(group.size() == 0);
        REQUIRE(completed.load() == (round + 1) * 8);
    }
}

TEST_CASE("ThreadGroup: destructor joins active workers", "[thread][thread_group]") {
    std::array<uint64_t, 16> results{};
    {
        ThreadGroup group;
        for (size_t i = 0; i < results.size(); ++i) {
            group.create([&, i] {
                std::this_thread::sleep_for(1ms);
                results[i] = i + 1;
            });
        }
    }
    for (size_t i = 0; i < results.size(); ++i)
        REQUIRE(results[i] == i + 1);
}

TEST_CASE("ThreadGroup: detach returns without joining and retains entries", "[thread][thread_group]") {
    GatedWork work;
    ThreadGroup group;
    work.create(group);
    group.detach();
    group.detach();
    group.join();
    REQUIRE(group.size() == 1);
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    work.release.set_value();
    REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(work.result.get());
    group.clear();
    REQUIRE(group.empty());
}

TEST_CASE("ThreadGroup: detached worker outlives group destruction", "[thread][thread_group]") {
    GatedWork work;
    {
        ThreadGroup group;
        work.create(group);
        group.detach();
    }
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    work.release.set_value();
    REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(work.result.get());
}

TEST_CASE("ThreadGroup: clear does not wait for detached workers", "[thread][thread_group]") {
    GatedWork work;
    ThreadGroup group;
    work.create(group);
    group.detach();
    group.clear();
    REQUIRE(group.empty());
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    work.release.set_value();
    REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(work.result.get());
}

TEST_CASE("ThreadGroup: mixed joined detached and active entries", "[thread][thread_group]") {
    uint64_t first{};
    uint64_t last{};
    GatedWork work;
    ThreadGroup group;
    group.create([&] { first = 42; });
    group.join();
    work.create(group);
    group.detach();
    group.create([&] { last = 99; });
    group.join();
    REQUIRE(first == 42);
    REQUIRE(last == 99);
    REQUIRE(group.size() == 3);
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    work.release.set_value();
    REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(work.result.get());
    group.clear();
    REQUIRE(group.empty());
}

TEST_CASE("ThreadGroup: move construction transfers active ownership", "[thread][thread_group]") {
    GatedWork work;
    ThreadGroup source;
    work.create(source);
    ThreadGroup target(std::move(source));
    REQUIRE(source.empty());
    REQUIRE(target.size() == 1);
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    source.clear();
    work.release.set_value();
    target.join();
    REQUIRE(work.result.wait_for(0ms) == std::future_status::ready);
    REQUIRE(work.result.get());
}

TEST_CASE("ThreadGroup: move assignment detaches old target workers", "[thread][thread_group]") {
    GatedWork old_work;
    GatedWork new_work;
    ThreadGroup target;
    ThreadGroup source;
    old_work.create(target);
    new_work.create(source);
    target = std::move(source);
    REQUIRE(source.empty());
    REQUIRE(target.size() == 1);
    REQUIRE(old_work.result.wait_for(0ms) == std::future_status::timeout);
    REQUIRE(new_work.result.wait_for(0ms) == std::future_status::timeout);
    new_work.release.set_value();
    target.clear();
    REQUIRE(target.empty());
    REQUIRE(new_work.result.wait_for(0ms) == std::future_status::ready);
    REQUIRE(new_work.result.get());
    REQUIRE(old_work.result.wait_for(0ms) == std::future_status::timeout);
    old_work.release.set_value();
    REQUIRE(old_work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(old_work.result.get());
}

TEST_CASE("ThreadGroup: self move assignment preserves active ownership", "[thread][thread_group]") {
    GatedWork work;
    ThreadGroup group;
    work.create(group);
    auto* alias = &group;
    auto& result = (group = std::move(*alias));
    REQUIRE(&result == &group);
    REQUIRE(group.size() == 1);
    work.release.set_value();
    group.join();
    REQUIRE(work.result.wait_for(0ms) == std::future_status::ready);
    REQUIRE(work.result.get());
}

TEST_CASE("ThreadGroup: move from empty group detaches target", "[thread][thread_group]") {
    GatedWork work;
    ThreadGroup target;
    ThreadGroup source;
    work.create(target);
    target = std::move(source);
    REQUIRE(target.empty());
    REQUIRE(source.empty());
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    work.release.set_value();
    REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(work.result.get());
}

TEST_CASE("ThreadGroup: move transfers joined and detached entries", "[thread][thread_group]") {
    GatedWork work;
    uint64_t result{};
    ThreadGroup source;
    source.create([&] { result = 77; });
    source.join();
    work.create(source);
    source.detach();
    ThreadGroup target(std::move(source));
    REQUIRE(source.empty());
    REQUIRE(target.size() == 2);
    target.clear();
    REQUIRE(target.empty());
    REQUIRE(result == 77);
    REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    work.release.set_value();
    REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
    REQUIRE(work.result.get());
}

TEST_CASE("ThreadGroup: moved-from group remains reusable", "[thread][thread_group]") {
    std::array<uint64_t, 2> results{};
    ThreadGroup source;
    source.create([&] { results[0] = 1; });
    ThreadGroup target(std::move(source));
    source.create([&] { results[1] = 2; });
    source.join();
    target.join();
    REQUIRE(source.size() == 1);
    REQUIRE(target.size() == 1);
    REQUIRE(results[0] == 1);
    REQUIRE(results[1] == 2);
}

TEST_CASE("ThreadGroup: repeated ownership transfer and destruction", "[thread][thread_group][stress]") {
    std::atomic<uint64_t> completed{};
    for (size_t round = 0; round < 32; ++round) {
        ThreadGroup source;
        for (size_t i = 0; i < 8; ++i)
            source.create([&] { completed.fetch_add(1, std::memory_order_relaxed); });
        ThreadGroup intermediate(std::move(source));
        ThreadGroup target;
        target = std::move(intermediate);
        REQUIRE(source.empty());
        REQUIRE(intermediate.empty());
        REQUIRE(target.size() == 8);
        target.join();
        REQUIRE(completed.load() == (round + 1) * 8);
    }
}

TEST_CASE("ThreadGroup: failed callable copy preserves existing workers", "[thread][thread_group]") {
    struct ThrowingCallable {
        ThrowingCallable() = default;
        ThrowingCallable(const ThrowingCallable&) {
            throw std::runtime_error("copy failed");
        }
        void operator()() const noexcept {}
    };

    uint64_t result{};
    ThreadGroup group;
    group.create([&] { result = 42; });
    ThrowingCallable callable;
    bool caught{};
    try {
        group.create(callable);
    }
    catch (const std::runtime_error&) {
        caught = true;
    }
    group.join();
    REQUIRE(caught);
    REQUIRE(group.size() == 1);
    REQUIRE(result == 42);
    group.create([&] { result += 1; });
    group.join();
    REQUIRE(result == 43);
    REQUIRE(group.size() == 2);
}

TEST_CASE("ThreadGroup: detach releases all independently gated workers", "[thread][thread_group]") {
    std::array<GatedWork, 8> works;
    ThreadGroup group;
    for (auto& work : works)
        work.create(group);
    group.detach();
    group.clear();
    REQUIRE(group.empty());
    for (auto& work : works)
        REQUIRE(work.result.wait_for(0ms) == std::future_status::timeout);
    for (auto& work : works)
        work.release.set_value();
    for (auto& work : works) {
        REQUIRE(work.result.wait_for(5s) == std::future_status::ready);
        REQUIRE(work.result.get());
    }
}
