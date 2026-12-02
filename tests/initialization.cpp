#include <catch2/catch_test_macros.hpp>

#include <synchronization/SpinLock.hpp>
#include <synchronization/TicketLock.hpp>
#include <synchronization/RWSpinLock.hpp>
#include <synchronization/Semaphore.hpp>
#include <synchronization/Barrier.hpp>
#include <synchronization/Latch.hpp>

#include <containers/ConcurrentStack.hpp>
#include <containers/ConcurrentQueue.hpp>
#include <containers/LockFreeStack.hpp>
#include <containers/LockFreeQueue.hpp>
#include <containers/SPSCRingBuffer.hpp>
#include <containers/MPMCRingBuffer.hpp>

#include <thread/ThreadGroup.hpp>
#include <thread/Backoff.hpp>

#include <execution/Task.hpp>
#include <execution/TaskQueue.hpp>
#include <execution/ThreadPool.hpp>
#include <execution/TaskGroup.hpp>

TEST_CASE("ConcurrencyXX initialization", "[initialization]") {
    REQUIRE(true);
}