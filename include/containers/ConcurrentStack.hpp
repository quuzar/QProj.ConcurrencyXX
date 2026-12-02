#pragma once
#include <vector>
#include <optional>
#include <mutex>
#include <utility>
#include <cstdint>

#include <synchronization/SpinLock.hpp>

namespace QProj::Concurrency {
    template<typename T>
    class ConcurrentStack {
    private:
        mutable SpinLock lock;
        std::vector<T> storage;

    public:
        ConcurrentStack() = default;

        ConcurrentStack(const ConcurrentStack&) = delete;
        ConcurrentStack(ConcurrentStack&&) = delete;

        ConcurrentStack& operator=(const ConcurrentStack&) = delete;
        ConcurrentStack& operator=(ConcurrentStack&&) = delete;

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

            std::optional<T> value(std::in_place, std::move(storage.back()));
            storage.pop_back();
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