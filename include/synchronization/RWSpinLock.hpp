#pragma once
#include <atomic>
#include <cstdint>

namespace QProj::Concurrency {
    class RWSpinLock {
    private:
        static constexpr uint64_t writer_mask = uint64_t{1} << 63;

        std::atomic<uint64_t> state{};

    public:
        RWSpinLock() = default;

        RWSpinLock(const RWSpinLock&) = delete;
        RWSpinLock(RWSpinLock&&) = delete;

        RWSpinLock& operator=(const RWSpinLock&) = delete;
        RWSpinLock& operator=(RWSpinLock&&) = delete;

        void lock() noexcept {
            uint64_t mask{};

            while (!state.compare_exchange_weak(
                mask,
                writer_mask,
                std::memory_order_acq_rel,
                std::memory_order_relaxed)) {
                mask = 0;
            }
        }
        bool try_lock() noexcept {
            uint64_t mask{};
            return state.compare_exchange_strong(
                mask,
                writer_mask,
                std::memory_order_acq_rel,
                std::memory_order_relaxed);
        }
        void unlock() noexcept {
            state.fetch_and(~writer_mask, std::memory_order_release);
        }

        void lock_shared() noexcept {
            while (!try_lock_shared());
        }

        bool try_lock_shared() noexcept {
            auto mask = state.load(std::memory_order_relaxed);

            if (mask & writer_mask)
                return false;

            return state.compare_exchange_strong(
                mask,
                mask + 1,
                std::memory_order_acq_rel,
                std::memory_order_relaxed);
        }

        void unlock_shared() noexcept {
            state.fetch_sub(1, std::memory_order_release);
        }
    };
}