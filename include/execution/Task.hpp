#pragma once
#include <functional>
#include <utility>

namespace QProj::Concurrency {
    class Task {
    private:
        std::move_only_function<void()> function;

    public:
        Task() noexcept = default;

        template<typename F>
        explicit Task(F&& func) {
            function = std::forward<F>(func);
        }

        Task(const Task&) = delete;
        Task(Task&&) noexcept = default;

        Task& operator=(const Task&) = delete;
        Task& operator=(Task&&) noexcept = default;

        void execute() {
            function();
        }

        explicit operator bool() const noexcept {
            return static_cast<bool>(function);
        }

        void reset() noexcept {
            function = nullptr;
        }
    };
}