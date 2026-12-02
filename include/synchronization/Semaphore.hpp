#pragma once
#include <atomic>
#include <cstdint>

namespace QProj::Concurrency {
    class Semaphore {
    private:
        std::atomic<uint64_t> count{};

    public:
        explicit Semaphore(uint64_t count) noexcept {
            this->count.store(count, std::memory_order_relaxed);
        }

        Semaphore(const Semaphore&) = delete;
        Semaphore(Semaphore&&) = delete;

        Semaphore& operator=(const Semaphore&) = delete;
        Semaphore& operator=(Semaphore&&) = delete;

        void acquire() noexcept {
            while (!try_acquire());
        }

        bool try_acquire() noexcept {
            auto result = count.load(std::memory_order_relaxed);

            while (result != 0) {
                if (count.compare_exchange_weak(
                    result,
                    result - 1,
                    std::memory_order_acq_rel,
                    std::memory_order_relaxed))
                    return true;
            }

            return false;
        }

        void release(uint64_t count = 1) noexcept {
            this->count.fetch_add(count, std::memory_order_release);
        }
    };
}