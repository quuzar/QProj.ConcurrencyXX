#pragma once
#include <atomic>
#include <cstdint>

namespace QProj::Concurrency {
    class Barrier {
    private:
        uint64_t capacity{};
        std::atomic<uint64_t> count{};
        std::atomic<uint64_t> generation{};

    public:
        explicit Barrier(uint64_t capacity) noexcept {
            this->capacity = capacity;
            count.store(capacity, std::memory_order_relaxed);
        }

        Barrier(const Barrier&) = delete;
        Barrier(Barrier&&) = delete;

        Barrier& operator=(const Barrier&) = delete;
        Barrier& operator=(Barrier&&) = delete;

        void arrive_and_wait() noexcept {
            auto current = generation.load(std::memory_order_acquire);

            if (count.fetch_sub(1, std::memory_order_acq_rel) == 1) {
                count.store(capacity, std::memory_order_relaxed);
                generation.fetch_add(1, std::memory_order_release);
                return;
            }

            while (generation.load(std::memory_order_acquire) == current);
        }
    };
}