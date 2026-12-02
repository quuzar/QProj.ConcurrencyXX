#pragma once
#include <atomic>

namespace QProj::Concurrency {
    class SpinLock {
    private:
        std::atomic_flag flag{};

    public:
        SpinLock() = default;

        SpinLock(const SpinLock&) = delete;
        SpinLock(SpinLock&&) = delete;

        SpinLock& operator=(const SpinLock&) = delete;
        SpinLock& operator=(SpinLock&&) = delete;

        void lock() noexcept {
            while (!try_lock());
        }
        bool try_lock() noexcept {
            return !flag.test_and_set(std::memory_order_acq_rel);
        }
        void unlock() noexcept {
            flag.clear(std::memory_order_release);
        }
    };
}