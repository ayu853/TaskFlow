cmake_minimum_required(VERSION 3.16)
project(ThreadPoolLib VERSION 1.0.0 LANGUAGES CXX)

# ---- C++20 ----
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---- Compiler warnings ----
add_compile_options(
    -Wall -Wextra -Wpedantic
    -Wno-unused-parameter   # too noisy in template-heavy code
)

# ---- Sanitizers in Debug builds ----
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    if(NOT APPLE)
        # On Linux, enable both ASAN and TSAN.
        # NOTE: ASAN and TSAN cannot be combined in the same binary.
        # Choose one.  We default to ThreadSanitizer for a concurrency library.
        option(USE_ASAN  "Enable AddressSanitizer"  OFF)
        option(USE_TSAN  "Enable ThreadSanitizer"   ON)
    else()
        # macOS doesn't ship TSAN for all clang versions; keep it optional.
        option(USE_ASAN  "Enable AddressSanitizer"  OFF)
        option(USE_TSAN  "Enable ThreadSanitizer"   OFF)
    endif()

    if(USE_TSAN AND USE_ASAN)
        message(FATAL_ERROR "ASAN and TSAN cannot be combined.")
    endif()

    if(USE_TSAN)
        message(STATUS "ThreadSanitizer enabled")
        add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=thread)
    elseif(USE_ASAN)
        message(STATUS "AddressSanitizer enabled")
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address)
    endif()
endif()

# ---- FetchContent: Google Test ----
include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
    GIT_SHALLOW    TRUE
)
# Prevent overriding parent project's compiler/linker settings on Windows
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# ---- Core library (header-only template code + a few .cpp files) ----
add_library(thread_pool_lib STATIC
    src/task_queue.cpp
    src/thread_pool.cpp
    src/scheduler.cpp
)
target_include_directories(thread_pool_lib PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(thread_pool_lib PUBLIC
    Threads::Threads
)
find_package(Threads REQUIRED)
target_link_libraries(thread_pool_lib PUBLIC Threads::Threads)

# ---- Tests ----
enable_testing()
add_subdirectory(tests)

# ---- Benchmarks ----
add_subdirectory(benchmarks)

# ---- Examples ----
add_executable(examples examples/main.cpp)
target_link_libraries(examples PRIVATE thread_pool_lib)
