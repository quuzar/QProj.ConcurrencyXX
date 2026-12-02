#pragma once
#include <deque>
#include <optional>
#include <mutex>
#include <condition_variable>
#include <utility>
#include <cstdint>

#include <execution/Task.hpp>
#include <synchronization/SpinLock.hpp>

namespace QProj::Concurrency {
    class TaskQueue {
    private:
        mutable SpinLock lock;
        std::condition_variable_any condition;

        std::deque<Task> storage;

        bool closed{};

    public:
        TaskQueue() = default;

        TaskQueue(const TaskQueue&) = delete;
        TaskQueue(TaskQueue&&) = delete;

        TaskQueue& operator=(const TaskQueue&) = delete;
        TaskQueue& operator=(TaskQueue&&) = delete;

        bool push(Task task) {
            {
                std::lock_guard<SpinLock> lock_g(lock);

                if (closed)
                    return false;

                storage.push_back(std::move(task));
            }

            condition.notify_one();

            return true;
        }

        std::optional<Task> try_pop() {
            std::lock_guard<SpinLock> lock_g(lock);

            if (storage.empty())
                return {};

            std::optional<Task> task(std::in_place, std::move(storage.front()));
            storage.pop_front();

            return task;
        }

        std::optional<Task> wait_pop() {
            std::unique_lock<SpinLock> lock_g(lock);

            condition.wait(lock_g, [this] {
                return closed || !storage.empty();
            });

            if (storage.empty())
                return {};

            std::optional<Task> task(std::in_place, std::move(storage.front()));
            storage.pop_front();

            return task;
        }

        void close() {
            {
                std::lock_guard<SpinLock> lock_g(lock);
                closed = true;
            }

            condition.notify_all();
        }

        void clear() {
            std::lock_guard<SpinLock> lock_g(lock);
            storage.clear();
        }

        uint64_t size() const noexcept {
            std::lock_guard<SpinLock> lock_g(lock);
            return storage.size();
        }

        bool empty() const noexcept {
            std::lock_guard<SpinLock> lock_g(lock);
            return storage.empty();
        }

        bool is_closed() const noexcept {
            std::lock_guard<SpinLock> lock_g(lock);
            return closed;
        }
    };
}