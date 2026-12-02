#pragma once
#include <thread>
#include <chrono>
#include <cstdint>
#include <immintrin.h>

namespace QProj::Concurrency {
    class Backoff {
    private:
        uint32_t count{};

        static constexpr uint32_t spin_limit = 8;
        static constexpr uint32_t yield_limit = 32;

    public:
        Backoff() = default;

        void wait() noexcept {
            if (count < spin_limit) {
                for (uint32_t i = 0; i < (uint32_t{1} << count); ++i)
                    _mm_pause();

                ++count;
            }
            else if (count < yield_limit) {
                std::this_thread::yield();
                ++count;
            }
            else {
                std::this_thread::sleep_for(std::chrono::microseconds(1));
            }
        }

        void reset() noexcept {
            count = 0;
        }
    };
}