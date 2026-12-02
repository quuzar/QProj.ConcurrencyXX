#pragma once
#include <atomic>
#include <cstdint>

namespace QProj::Concurrency {
    class Latch {
    private:
        std::atomic<uint64_t> count{};

    public:
        explicit Latch(uint64_t count) noexcept {
            this->count.store(count, std::memory_order_relaxed);
        }

        Latch(const Latch&) = delete;
        Latch(Latch&&) = delete;

        Latch& operator=(const Latch&) = delete;
        Latch& operator=(Latch&&) = delete;

        void count_down(uint64_t count = 1) noexcept {
            this->count.fetch_sub(count, std::memory_order_acq_rel);
        }

        bool try_wait() const noexcept {
            return count.load(std::memory_order_acquire) == 0;
        }

        void wait() const noexcept {
            while (!try_wait());
        }

        void arrive_and_wait(uint64_t count = 1) noexcept {
            count_down(count);
            wait();
        }
    };
}