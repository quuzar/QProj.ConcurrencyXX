#pragma once
#include <atomic>
#include <optional>
#include <memory>
#include <utility>
#include <cstdint>
#include <cstddef>
#include <bit>

namespace QProj::Concurrency {
    template<typename T, uint64_t capacity = 4096>
    class SPSCRingBuffer {
    private:
        static_assert(std::has_single_bit(capacity));

        static constexpr uint64_t mask = capacity - 1;

        alignas(T) std::byte memory[capacity * sizeof(T)];

        alignas(64) std::atomic<uint64_t> read{};
        alignas(64) std::atomic<uint64_t> write{};

        T* address(uint64_t index) noexcept {
            return reinterpret_cast<T*>(memory + (index & mask) * sizeof(T));
        }

    public:
        SPSCRingBuffer() = default;

        SPSCRingBuffer(const SPSCRingBuffer&) = delete;
        SPSCRingBuffer(SPSCRingBuffer&&) = delete;

        SPSCRingBuffer& operator=(const SPSCRingBuffer&) = delete;
        SPSCRingBuffer& operator=(SPSCRingBuffer&&) = delete;

        bool try_push(const T& value) {
            return try_emplace(value);
        }

        bool try_push(T&& value) {
            return try_emplace(std::move(value));
        }

        template<typename... Args>
        bool try_emplace(Args&&... args) {
            auto w = write.load(std::memory_order_relaxed);
            auto r = read.load(std::memory_order_acquire);

            if (w - r == capacity)
                return false;

            std::construct_at(address(w), std::forward<Args>(args)...);

            write.store(w + 1, std::memory_order_release);

            return true;
        }

        std::optional<T> try_pop() {
            auto r = read.load(std::memory_order_relaxed);
            auto w = write.load(std::memory_order_acquire);

            if (r == w)
                return {};

            auto ptr = std::launder(address(r));

            std::optional<T> value(std::in_place, std::move(*ptr));

            std::destroy_at(ptr);

            read.store(r + 1, std::memory_order_release);

            return value;
        }

        void clear() noexcept {
            auto r = read.load(std::memory_order_relaxed);
            auto w = write.load(std::memory_order_relaxed);

            while (r != w) {
                std::destroy_at(std::launder(address(r)));
                ++r;
            }

            read.store(0, std::memory_order_relaxed);
            write.store(0, std::memory_order_relaxed);
        }

        uint64_t size() const noexcept {
            uint64_t r{};
            uint64_t w{};

            do {
                r = read.load(std::memory_order_acquire);
                w = write.load(std::memory_order_acquire);
            }
            while (r != read.load(std::memory_order_acquire));

            return w - r;
        }

        bool empty() const noexcept {
            return size() == 0;
        }

        bool full() const noexcept {
            return size() == capacity;
        }

        ~SPSCRingBuffer() {
            clear();
        }
    };
}