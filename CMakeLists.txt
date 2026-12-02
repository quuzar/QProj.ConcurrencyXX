cmake_minimum_required(VERSION 3.25)

project(ConcurrencyXX VERSION 0.1.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

add_library(ConcurrencyXX INTERFACE)
add_library(ConcurrencyXX::ConcurrencyXX ALIAS ConcurrencyXX)

target_compile_features(ConcurrencyXX INTERFACE cxx_std_23)

target_include_directories(ConcurrencyXX INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(ConcurrencyXX INTERFACE
        Threads::Threads
)

option(CONCURRENCYXX_BUILD_TESTS "Build ConcurrencyXX tests" ${PROJECT_IS_TOP_LEVEL})

if(CONCURRENCYXX_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

option(CONCURRENCYXX_BUILD_SANITIZERS "Build sanitizer tests" OFF)

if(CONCURRENCYXX_BUILD_SANITIZERS)
    enable_testing()
    add_subdirectory(sanitizers)
endif()