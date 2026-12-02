#pragma once
#include <thread>
#include <future>
#include <functional>
#include <utility>
#include <type_traits>
#include <stdexcept>
#include <cstdint>

#include <execution/Task.hpp>
#include <execution/TaskQueue.hpp>
#include <thread/ThreadGroup.hpp>

namespace QProj::Concurrency {
    class ThreadPool {
    private:
        TaskQueue queue;
        ThreadGroup workers;

        void worker() {
            while (auto task = queue.wait_pop())
                task->execute();
        }

    public:
        explicit ThreadPool(uint64_t count = std::thread::hardware_concurrency()) {
            if (count == 0)
                count = 1;

            try {
                for (uint64_t i = 0; i < count; ++i) {
                    workers.create([this] {
                        worker();
                    });
                }
            }
            catch (...) {
                queue.close();
                throw;
            }
        }

        ThreadPool(const ThreadPool&) = delete;
        ThreadPool(ThreadPool&&) = delete;

        ThreadPool& operator=(const ThreadPool&) = delete;
        ThreadPool& operator=(ThreadPool&&) = delete;

        template<typename F, typename... Args>
        auto submit(F&& func, Args&&... args) {
            using result_type = std::invoke_result_t<std::decay_t<F>, std::decay_t<Args>...>;

            std::packaged_task<result_type()> task(
                [func = std::forward<F>(func), ... args = std::forward<Args>(args)]() mutable -> result_type {
                    return std::invoke(std::move(func), std::move(args)...);
                }
            );

            auto future = task.get_future();

            if (!queue.push(Task(std::move(task))))
                throw std::runtime_error("ThreadPool is closed");

            return future;
        }

        void shutdown() {
            queue.close();
            workers.join();
        }

        uint64_t size() const noexcept {
            return workers.size();
        }

        uint64_t pending() const noexcept {
            return queue.size();
        }

        bool is_closed() const noexcept {
            return queue.is_closed();
        }

        ~ThreadPool() {
            shutdown();
        }
    };
}