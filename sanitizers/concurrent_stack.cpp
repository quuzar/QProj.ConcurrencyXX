#include <containers/ConcurrentStack.hpp>
#include "stress.hpp"

int main() {
    return stress::run<QProj::Concurrency::ConcurrentStack, false, false>();
}
