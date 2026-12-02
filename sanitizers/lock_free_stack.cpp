#include <containers/LockFreeStack.hpp>
#include "stress.hpp"

int main() {
    return stress::run<QProj::Concurrency::LockFreeStack, false, true>();
}
