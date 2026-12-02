#pragma once
#include <atomic>
#include <optional>
#include <utility>
#include <cstdint>
#include <bit>
#include <exception>

#include <thread/Backoff.hpp>

namespace QProj::Concurrency {
    template<typename T>
    class LockFreeStack {
    private:
        struct Node {
            T value;

            Node* next{};
            Node* retired_next{};
        };

        static constexpr uint64_t hazard_count = 256;
        static constexpr uint64_t bitmap_count = hazard_count / 64;

        static inline std::atomic<uint64_t> occupied[bitmap_count]{};

        static uint64_t acquire_index() noexcept {
            for (uint64_t i = 0; i < bitmap_count; ++i) {
                auto mask = occupied[i].load(std::memory_order_relaxed);

                while (~mask != 0) {
                    auto bit = std::countr_zero(~mask);

                    if (occupied[i].compare_exchange_weak(
                        mask,
                        mask | (uint64_t{1} << bit),
                        std::memory_order_acquire,
                        std::memory_order_relaxed))
                        return i * 64 + bit;
                }
            }

            std::terminate();
        }

        static void release_index(uint64_t index) noexcept {
            occupied[index / 64].fetch_and(
                ~(uint64_t{1} << (index % 64)),
                std::memory_order_release);
        }

        struct ThreadSlot {
            uint64_t index{};

            ThreadSlot() noexcept {
                index = acquire_index();
            }

            ThreadSlot(const ThreadSlot&) = delete;
            ThreadSlot(ThreadSlot&&) = delete;

            ThreadSlot& operator=(const ThreadSlot&) = delete;
            ThreadSlot& operator=(ThreadSlot&&) = delete;

            ~ThreadSlot() {
                release_index(index);
            }
        };

        static uint64_t thread_index() noexcept {
            thread_local ThreadSlot slot;
            return slot.index;
        }

        std::atomic<Node*> head{};
        std::atomic<Node*> retired{};

        std::atomic<Node*> hazards[hazard_count]{};

        Node* protect(uint64_t index) noexcept {
            Node* node{};

            do {
                node = head.load(std::memory_order_seq_cst);
                hazards[index].store(node, std::memory_order_seq_cst);
            }
            while (node != head.load(std::memory_order_seq_cst));

            return node;
        }

        void unprotect(uint64_t index) noexcept {
            hazards[index].store(nullptr, std::memory_order_seq_cst);
        }

        bool is_protected(Node* node) const noexcept {
            for (const auto& hazard : hazards) {
                if (hazard.load(std::memory_order_seq_cst) == node)
                    return true;
            }

            return false;
        }

        void retire(Node* node) noexcept {
            node->retired_next = retired.load(std::memory_order_relaxed);

            while (!retired.compare_exchange_weak(
                node->retired_next,
                node,
                std::memory_order_seq_cst,
                std::memory_order_relaxed));
        }

        void reclaim() noexcept {
            auto node = retired.exchange(nullptr, std::memory_order_seq_cst);

            while (node) {
                auto next = node->retired_next;

                if (is_protected(node))
                    retire(node);
                else
                    delete node;

                node = next;
            }
        }

        void push_node(Node* node) noexcept {
            node->next = head.load(std::memory_order_relaxed);

            while (!head.compare_exchange_weak(
                node->next,
                node,
                std::memory_order_seq_cst,
                std::memory_order_relaxed));
        }

    public:
        LockFreeStack() = default;

        LockFreeStack(const LockFreeStack&) = delete;
        LockFreeStack(LockFreeStack&&) = delete;

        LockFreeStack& operator=(const LockFreeStack&) = delete;
        LockFreeStack& operator=(LockFreeStack&&) = delete;

        void push(const T& value) {
            auto new_node = new Node(value);

            push_node(new_node);
        }

        void push(T&& value) {
            auto new_node = new Node(std::move(value));

            push_node(new_node);
        }

        template<typename... Args>
        void emplace(Args&&... args) {
            auto new_node = new Node(T(std::forward<Args>(args)...));

            push_node(new_node);
        }

        std::optional<T> try_pop() {
            auto index = thread_index();

            while (true) {
                auto node = protect(index);

                if (!node) {
                    unprotect(index);
                    return {};
                }

                if (!head.compare_exchange_weak(
                    node,
                    node->next,
                    std::memory_order_seq_cst,
                    std::memory_order_relaxed))
                    continue;

                std::optional<T> value;

                try {
                    value.emplace(std::move(node->value));
                }
                catch (...) {
                    retire(node);
                    unprotect(index);
                    reclaim();
                    throw;
                }

                retire(node);
                unprotect(index);
                reclaim();

                return value;
            }
        }

        void clear() noexcept {
            auto node = head.exchange(nullptr, std::memory_order_seq_cst);

            while (node) {
                auto next = node->next;

                delete node;

                node = next;
            }

            node = retired.exchange(nullptr, std::memory_order_seq_cst);

            while (node) {
                auto next = node->retired_next;

                delete node;

                node = next;
            }
        }

        bool empty() const noexcept {
            return head.load(std::memory_order_seq_cst) == nullptr;
        }

        ~LockFreeStack() {
            clear();
        }
    };
}