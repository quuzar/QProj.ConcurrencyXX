#include <containers/ConcurrentQueue.hpp>
#include "stress.hpp"

int main() {
    return stress::run<QProj::Concurrency::ConcurrentQueue, true, false>();
}
