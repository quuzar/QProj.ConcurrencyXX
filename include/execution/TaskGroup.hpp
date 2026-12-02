#pragma once
#include <atomic>
#include <memory>
#include <future>
#include <functional>
#include <utility>
#include <type_traits>
#include <cstdint>

#include <execution/ThreadPool.hpp>

namespace QProj::Concurrency {
    class TaskGroup {
    private:
        struct State {
            std::atomic<uint64_t> pending{};

            void complete() noexcept {
                if (pending.fetch_sub(1, std::memory_order_acq_rel) == 1)
                    pending.notify_all();
            }
        };

        struct Completion {
            State& state;

            ~Completion() {
                state.complete();
            }
        };

        ThreadPool* pool{};
        std::shared_ptr<State> state = std::make_shared<State>();

    public:
        explicit TaskGroup(ThreadPool& pool) {
            this->pool = &pool;
        }

        TaskGroup(const TaskGroup&) = delete;
        TaskGroup(TaskGroup&&) = delete;

        TaskGroup& operator=(const TaskGroup&) = delete;
        TaskGroup& operator=(TaskGroup&&) = delete;

        template<typename F, typename... Args>
        auto submit(F&& func, Args&&... args) {
            using result_type = std::invoke_result_t<std::decay_t<F>, std::decay_t<Args>...>;

            std::packaged_task<result_type()> task(
                [func = std::forward<F>(func), ... args = std::forward<Args>(args)]() mutable -> result_type {
                    return std::invoke(std::move(func), std::move(args)...);
                }
            );

            auto future = task.get_future();
            auto shared = state;

            shared->pending.fetch_add(1, std::memory_order_relaxed);

            try {
                pool->submit([shared, task = std::move(task)]() mutable {
                    Completion completion{*shared};
                    task();
                });
            }
            catch (...) {
                shared->complete();
                throw;
            }

            return future;
        }

        void wait() const noexcept {
            auto count = state->pending.load(std::memory_order_acquire);

            while (count != 0) {
                state->pending.wait(count, std::memory_order_acquire);
                count = state->pending.load(std::memory_order_acquire);
            }
        }

        uint64_t pending() const noexcept {
            return state->pending.load(std::memory_order_acquire);
        }

        bool empty() const noexcept {
            return pending() == 0;
        }

        ~TaskGroup() {
            wait();
        }
    };
}