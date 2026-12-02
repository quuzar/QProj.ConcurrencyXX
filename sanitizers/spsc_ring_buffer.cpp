#include <containers/SPSCRingBuffer.hpp>
#include "stress.hpp"

using QProj::Concurrency::SPSCRingBuffer;
using stress::check;
using stress::Payload;
using stress::Throwing;

template<uint64_t capacity>
void sequential() {
    auto buffer = std::make_unique<SPSCRingBuffer<Payload, capacity>>();
    for (uint64_t round = 0; round < 64; ++round) {
        check(buffer->empty() && buffer->size() == 0, "initial empty");
        for (uint64_t i = 0; i < capacity; ++i)
            check(buffer->try_emplace(round * capacity + i), "fill");
        check(buffer->full() && buffer->size() == capacity, "full state");
        check(!buffer->try_emplace(0), "overwrite full");
        for (uint64_t i = 0; i < capacity; ++i) {
            auto v = buffer->try_pop();
            check(v && v->valid() && v->id == round * capacity + i, "FIFO wrap");
        }
        check(!buffer->try_pop(), "empty pop");
    }
    check(buffer->try_emplace(0), "reuse");
    buffer->clear();
    check(buffer->empty() && Payload::live.load() == 0, "clear lifetime");
    check(buffer->try_emplace(1), "destructor setup");
    buffer.reset();
    check(Payload::live.load() == 0, "destructor lifetime");
}

template<uint64_t capacity>
void transfer(uint64_t total) {
    auto buffer = std::make_unique<SPSCRingBuffer<Payload, capacity>>();
    std::atomic<bool> done{};
    std::thread producer([&] {
        for (uint64_t i = 0; i < total; ++i) {
            while (!buffer->try_emplace(i))
                std::this_thread::yield();
        }
    });
    std::thread consumer([&] {
        for (uint64_t i = 0; i < total;) {
            auto v = buffer->try_pop();
            if (!v) {
                std::this_thread::yield();
                continue;
            }
            check(v->valid() && v->id == i, "SPSC order or corruption");
            ++i;
        }
        done.store(true, std::memory_order_release);
    });
    std::thread observer([&] {
        while (!done.load(std::memory_order_acquire)) {
            check(buffer->size() <= capacity, "invalid observed size");
            (void)buffer->empty();
            (void)buffer->full();
            std::this_thread::yield();
        }
    });
    producer.join();
    consumer.join();
    observer.join();
    check(buffer->empty() && Payload::live.load() == 0, "transfer lifetime");
}

void exceptions() {
    SPSCRingBuffer<Throwing, 4> buffer;
    Throwing::fail = true;
    bool caught{};
    try { (void)buffer.try_emplace(1); }
    catch (const std::runtime_error&) { caught = true; }
    check(caught && buffer.empty(), "failed construction");
    Throwing::fail = false;
    check(buffer.try_emplace(2), "emplace");
    Throwing::fail = true;
    caught = false;
    try { (void)buffer.try_pop(); }
    catch (const std::runtime_error&) { caught = true; }
    check(caught && buffer.size() == 1, "failed extraction");
    Throwing::fail = false;
    auto v = buffer.try_pop();
    check(v && v->value == 2, "retry extraction");
    v.reset();
    check(Throwing::live == 0, "exception lifetime");
}

int main() {
    std::cout << "sequential\n" << std::flush;
    sequential<1>();
    sequential<2>();
    sequential<8>();
    sequential<256>();
    sequential<4096>();
    std::cout << "exceptions\n" << std::flush;
    exceptions();
    std::cout << "transfer\n" << std::flush;
    transfer<1>(50000);
    transfer<2>(50000);
    transfer<64>(200000);
    transfer<4096>(200000);
    std::cout << "PASS\n";
}
