#pragma once
#include <atomic>
#include <optional>
#include <utility>
#include <cstdint>
#include <bit>
#include <exception>

namespace QProj::Concurrency {
    template<typename T>
    class LockFreeQueue {
    private:
        struct Node {
            std::optional<T> value;
            std::atomic<Node*> next{};

            Node* retired_next{};
            uint64_t retired_epoch{};
        };

        static constexpr uint64_t thread_count = 256;
        static constexpr uint64_t bitmap_count = thread_count / 64;
        static constexpr uint64_t epoch_count = 3;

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
        std::atomic<Node*> tail{};

        std::atomic<uint64_t> epoch{1};
        mutable std::atomic<uint64_t> epochs[thread_count]{};

        std::atomic<Node*> retired[epoch_count]{};

        void enter_epoch(uint64_t index) const noexcept {
            uint64_t current{};

            do {
                current = epoch.load(std::memory_order_seq_cst);
                epochs[index].store(current, std::memory_order_seq_cst);
            }
            while (current != epoch.load(std::memory_order_seq_cst));
        }

        void leave_epoch(uint64_t index) const noexcept {
            epochs[index].store(0, std::memory_order_seq_cst);
        }

        bool try_advance_epoch() noexcept {
            auto current = epoch.load(std::memory_order_seq_cst);

            if (current == UINT64_MAX)
                return false;

            for (const auto& slot : epochs) {
                auto active = slot.load(std::memory_order_seq_cst);

                if (active != 0 && active != current)
                    return false;
            }

            return epoch.compare_exchange_strong(
                current,
                current + 1,
                std::memory_order_seq_cst,
                std::memory_order_seq_cst);
        }

        void retire(Node* node) noexcept {
            node->retired_epoch = epoch.load(std::memory_order_seq_cst);
            push_retired(node);
        }

        void push_retired(Node* node) noexcept {
            auto& list = retired[node->retired_epoch % epoch_count];

            node->retired_next = list.load(std::memory_order_relaxed);

            while (!list.compare_exchange_weak(
                node->retired_next,
                node,
                std::memory_order_seq_cst,
                std::memory_order_relaxed));
        }

        void reclaim() noexcept {
            if (!try_advance_epoch())
                return;

            auto current = epoch.load(std::memory_order_seq_cst);

            if (current <= 2)
                return;

            auto oldest = current - 2;

            auto node = retired[oldest % epoch_count].exchange(
                nullptr,
                std::memory_order_seq_cst);

            while (node) {
                auto next = node->retired_next;

                if (node->retired_epoch <= oldest)
                    delete node;
                else
                    push_retired(node);

                node = next;
            }
        }

        void push_node(Node* node) noexcept {
            auto index = thread_index();

            enter_epoch(index);

            while (true) {
                auto last = tail.load(std::memory_order_seq_cst);
                auto next = last->next.load(std::memory_order_seq_cst);

                if (last != tail.load(std::memory_order_seq_cst))
                    continue;

                if (!next) {
                    if (last->next.compare_exchange_weak(
                        next,
                        node,
                        std::memory_order_seq_cst,
                        std::memory_order_seq_cst)) {

                        tail.compare_exchange_strong(
                            last,
                            node,
                            std::memory_order_seq_cst,
                            std::memory_order_seq_cst);

                        break;
                    }
                }
                else {
                    tail.compare_exchange_weak(
                        last,
                        next,
                        std::memory_order_seq_cst,
                        std::memory_order_seq_cst);
                }
            }

            leave_epoch(index);
        }

    public:
        LockFreeQueue() {
            auto node = new Node{};

            head.store(node, std::memory_order_relaxed);
            tail.store(node, std::memory_order_relaxed);
        }

        LockFreeQueue(const LockFreeQueue&) = delete;
        LockFreeQueue(LockFreeQueue&&) = delete;

        LockFreeQueue& operator=(const LockFreeQueue&) = delete;
        LockFreeQueue& operator=(LockFreeQueue&&) = delete;

        void push(const T& value) {
            push_node(new Node{std::optional<T>(std::in_place, value)});
        }

        void push(T&& value) {
            push_node(new Node{std::optional<T>(std::in_place, std::move(value))});
        }

        template<typename... Args>
        void emplace(Args&&... args) {
            push_node(new Node{std::optional<T>(
                std::in_place,
                std::forward<Args>(args)...)});
        }

        std::optional<T> try_pop() {
            auto index = thread_index();

            enter_epoch(index);

            while (true) {
                auto first = head.load(std::memory_order_seq_cst);
                auto last = tail.load(std::memory_order_seq_cst);
                auto next = first->next.load(std::memory_order_seq_cst);

                if (first != head.load(std::memory_order_seq_cst))
                    continue;

                if (first == last) {
                    if (!next) {
                        leave_epoch(index);
                        reclaim();
                        return {};
                    }

                    tail.compare_exchange_weak(
                        last,
                        next,
                        std::memory_order_seq_cst,
                        std::memory_order_seq_cst);

                    continue;
                }

                if (!head.compare_exchange_weak(
                    first,
                    next,
                    std::memory_order_seq_cst,
                    std::memory_order_seq_cst))
                    continue;

                retire(first);

                std::optional<T> value;

                try {
                    value.emplace(std::move(*next->value));
                }
                catch (...) {
                    next->value.reset();

                    leave_epoch(index);
                    reclaim();

                    throw;
                }

                next->value.reset();

                leave_epoch(index);
                reclaim();

                return value;
            }
        }

        void clear() noexcept {
            auto dummy = head.load(std::memory_order_relaxed);
            auto node = dummy->next.exchange(nullptr, std::memory_order_relaxed);

            dummy->value.reset();
            tail.store(dummy, std::memory_order_relaxed);

            while (node) {
                auto next = node->next.load(std::memory_order_relaxed);

                delete node;

                node = next;
            }

            for (auto& list : retired) {
                node = list.exchange(nullptr, std::memory_order_relaxed);

                while (node) {
                    auto next = node->retired_next;

                    delete node;

                    node = next;
                }
            }
        }

        bool empty() const noexcept {
            auto index = thread_index();

            enter_epoch(index);

            auto result = head.load(std::memory_order_seq_cst)
                ->next.load(std::memory_order_seq_cst) == nullptr;

            leave_epoch(index);

            return result;
        }

        ~LockFreeQueue() {
            clear();

            delete head.load(std::memory_order_relaxed);
        }
    };
}