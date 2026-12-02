#include <containers/LockFreeQueue.hpp>
#include "stress.hpp"

int main() {
    return stress::run<QProj::Concurrency::LockFreeQueue, true, true>();
}
