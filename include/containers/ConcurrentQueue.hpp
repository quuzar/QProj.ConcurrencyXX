#pragma once
#include <deque>
#include <optional>
#include <mutex>
#include <utility>
#include <cstdint>

#include <synchronization/SpinLock.hpp>

namespace QProj::Concurrency {
    template<typename T>
    class ConcurrentQueue {
    private:
        mutable SpinLock lock;
        std::deque<T> storage;

    public:
        ConcurrentQueue() = default;

        ConcurrentQueue(const ConcurrentQueue&) = delete;
        ConcurrentQueue(ConcurrentQueue&&) = delete;

        ConcurrentQueue& operator=(const ConcurrentQueue&) = delete;
        ConcurrentQueue& operator=(ConcurrentQueue&&) = delete;

        void push(const T& value) {
            std::lock_guard<SpinLock> lock_g(lock);
            storage.push_back(value);
        }

        void push(T&& value) {
            std::lock_guard<SpinLock> lock_g(lock);
            storage.push_back(std::move(value));
        }

        template<typename... Args>
        void emplace(Args&&... args) {
            std::lock_guard<SpinLock> lock_g(lock);
            storage.emplace_back(std::forward<Args>(args)...);
        }

        std::optional<T> try_pop() {
            std::lock_guard<SpinLock> lock_g(lock);

            if (storage.empty())
                return {};

            std::optional<T> value(std::in_place, std::move(storage.front()));
            storage.pop_front();
            return value;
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
    };
}