#pragma once
#include <thread>
#include <vector>
#include <cstdint>
#include <utility>

namespace QProj::Concurrency {
    class ThreadGroup {
    private:
        std::vector<std::thread> threads;

    public:
        ThreadGroup() = default;

        ThreadGroup(const ThreadGroup&) = delete;
        ThreadGroup(ThreadGroup&& thread_g_) noexcept  {
            threads = std::move(thread_g_.threads);
        };

        ThreadGroup& operator=(const ThreadGroup&) = delete;
        ThreadGroup& operator=(ThreadGroup&& thread_g_) noexcept {
            if (this == &thread_g_)
                return *this;

            detach();
            threads = std::move(thread_g_.threads);

            return *this;
        }

        ~ThreadGroup() {
            clear();
        }

        template<typename F, typename... Args>
        void create(F&& func, Args&&... args) {
            threads.emplace_back(
                std::forward<F>(func),
                std::forward<Args>(args)...
            );
        }

        void join() {
            for (auto& t: threads) {
                if (t.joinable())
                    t.join();
            }
        }

        void detach() {
            for (auto& t: threads) {
                if (t.joinable())
                    t.detach();
            }
        }

        void clear() {
            join();
            threads.clear();
        }

        uint64_t size() const noexcept {
            return threads.size();
        }
        bool empty() const noexcept {
            return threads.empty();
        }
    };
}