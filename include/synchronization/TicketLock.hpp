#pragma once
#include <atomic>
#include <cstdint>

namespace QProj::Concurrency {
    class TicketLock {
    private:
        std::atomic<uint64_t> next{};
        std::atomic<uint64_t> current{};

    public:
        TicketLock() = default;

        TicketLock(const TicketLock&) = delete;
        TicketLock(TicketLock&&) = delete;

        TicketLock& operator=(const TicketLock&) = delete;
        TicketLock& operator=(TicketLock&&) = delete;

        void lock() noexcept {
            auto cur = next.fetch_add(1, std::memory_order_relaxed);

            while (current.load(std::memory_order_acquire) != cur);
        }

        bool try_lock() noexcept {
            auto cur = current.load(std::memory_order_acquire);

            return next.compare_exchange_strong(
                cur, cur + 1,
                std::memory_order_relaxed,
                std::memory_order_relaxed
            );
        }

        void unlock() noexcept {
            current.fetch_add(1, std::memory_order_release);
        }
    };
}