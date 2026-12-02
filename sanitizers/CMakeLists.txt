cmake_minimum_required(VERSION 3.25)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(ConcurrencyXXSanitizers LANGUAGES CXX)
    enable_testing()
endif()

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "MSVC or clang-cl on Windows required")
endif()

find_package(Threads REQUIRED)

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    execute_process(
            COMMAND "${CMAKE_CXX_COMPILER}" /clang:-print-resource-dir
            OUTPUT_VARIABLE CLANG_RESOURCE_DIR
            OUTPUT_STRIP_TRAILING_WHITESPACE
            COMMAND_ERROR_IS_FATAL ANY
    )

    set(CLANG_RUNTIME_DIR "${CLANG_RESOURCE_DIR}/lib/windows")
    get_filename_component(CLANG_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)

    find_file(CLANG_ASAN_DLL
            NAMES clang_rt.asan_dynamic-x86_64.dll
            PATHS "${CLANG_RUNTIME_DIR}" "${CLANG_BIN_DIR}"
            NO_DEFAULT_PATH
            REQUIRED
    )

    foreach(RUNTIME IN ITEMS clang_rt.asan_dynamic-x86_64.lib clang_rt.asan_dynamic_runtime_thunk-x86_64.lib)
        if(NOT EXISTS "${CLANG_RUNTIME_DIR}/${RUNTIME}")
            message(FATAL_ERROR "Missing LLVM compiler-rt: ${CLANG_RUNTIME_DIR}/${RUNTIME}")
        endif()
    endforeach()
endif()

foreach(NAME IN ITEMS
        concurrent_stack
        concurrent_queue
        lock_free_stack
        lock_free_queue
        spsc_ring_buffer
)
    set(TARGET sanitizer_${NAME})

    add_executable(${TARGET} ${NAME}.cpp)
    target_compile_features(${TARGET} PRIVATE cxx_std_23)

    target_include_directories(${TARGET} PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/../include"
    )

    target_compile_options(${TARGET} PRIVATE
            /fsanitize=address
            /Zi
            /O1
            /UNDEBUG
    )

    target_link_options(${TARGET} PRIVATE
            /DEBUG
            /INCREMENTAL:NO
    )

    set_target_properties(${TARGET} PROPERTIES
            MSVC_RUNTIME_LIBRARY MultiThreadedDLL
            CXX_EXTENSIONS OFF
    )

    target_link_libraries(${TARGET} PRIVATE Threads::Threads)

    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(${TARGET} PRIVATE
                /clang:-fsanitize=undefined
                /clang:-fno-sanitize-recover=all
                /clang:-fno-omit-frame-pointer
        )

        target_link_directories(${TARGET} PRIVATE "${CLANG_RUNTIME_DIR}")

        target_link_libraries(${TARGET} PRIVATE
                "${CLANG_RUNTIME_DIR}/clang_rt.asan_dynamic-x86_64.lib"
        )

        target_link_options(${TARGET} PRIVATE
                "/WHOLEARCHIVE:${CLANG_RUNTIME_DIR}/clang_rt.asan_dynamic_runtime_thunk-x86_64.lib"
        )

        add_custom_command(TARGET ${TARGET} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CLANG_ASAN_DLL}"
                "$<TARGET_FILE_DIR:${TARGET}>"
                VERBATIM
        )
    endif()

    add_test(NAME ${TARGET} COMMAND ${TARGET})

    set_tests_properties(${TARGET} PROPERTIES
            TIMEOUT 600
            LABELS sanitizers
            ENVIRONMENT "ASAN_OPTIONS=halt_on_error=1:detect_leaks=0;UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1"
    )
endforeach()