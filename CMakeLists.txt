cmake_minimum_required(VERSION 3.20)
project(LogSearcher
    VERSION     1.0.0
    LANGUAGES   CXX
    DESCRIPTION "High-performance mmap-based log search engine with concurrency benchmarking"
)

# ── C++20 Standard ──────────────────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ── Compiler Flags ──────────────────────────────────────────────────────────
if(MSVC)
    add_compile_options(/W4 /permissive- /Zc:__cplusplus)
    # Release: full optimization + link-time code generation
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /GL /DNDEBUG")
    set(CMAKE_EXE_LINKER_FLAGS_RELEASE "/LTCG")
else()
    add_compile_options(-Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    # Release: aggressive optimization + native arch + LTO
    set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native -flto -DNDEBUG")
    # ThreadSanitizer build type
    set(CMAKE_CXX_FLAGS_TSAN "-g -fsanitize=thread -fno-omit-frame-pointer")
    set(CMAKE_EXE_LINKER_FLAGS_TSAN "-fsanitize=thread")
    # AddressSanitizer build type
    set(CMAKE_CXX_FLAGS_ASAN "-g -fsanitize=address -fno-omit-frame-pointer")
    set(CMAKE_EXE_LINKER_FLAGS_ASAN "-fsanitize=address")
endif()

# ── Core Library ────────────────────────────────────────────────────────────
add_library(logsearcher_core STATIC
    src/core/mmap_reader.cpp
    src/core/chunk_splitter.cpp
    src/core/search_engine.cpp
    src/core/file_walker.cpp
)
target_include_directories(logsearcher_core PUBLIC include)

# ── V1: Mutex Thread Pool ──────────────────────────────────────────────────
# Header-only — no .cpp needed
add_library(logsearcher_pool_v1 INTERFACE)
target_include_directories(logsearcher_pool_v1 INTERFACE include)
target_link_libraries(logsearcher_pool_v1 INTERFACE logsearcher_core)

# ── V2: Lock-Free Work-Stealing Pool ───────────────────────────────────────
# Header-only — no .cpp needed
add_library(logsearcher_pool_v2 INTERFACE)
target_include_directories(logsearcher_pool_v2 INTERFACE include)
target_link_libraries(logsearcher_pool_v2 INTERFACE logsearcher_core)

# ── Benchmark Library ──────────────────────────────────────────────────────
add_library(logsearcher_bench STATIC
    src/bench/benchmark_harness.cpp
    src/bench/metrics.cpp
    src/bench/report.cpp
)
target_include_directories(logsearcher_bench PUBLIC include)
target_link_libraries(logsearcher_bench PUBLIC logsearcher_core)

# ── Main Executable ────────────────────────────────────────────────────────
add_executable(logsearcher src/main.cpp)
target_link_libraries(logsearcher PRIVATE
    logsearcher_core
    logsearcher_pool_v1
    logsearcher_pool_v2
    logsearcher_bench
)

# Platform-specific linking
if(UNIX)
    target_link_libraries(logsearcher PRIVATE pthread)
endif()

# ── Testing ─────────────────────────────────────────────────────────────────
option(LOGSEARCHER_BUILD_TESTS "Build unit tests" ON)
if(LOGSEARCHER_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ── Install ─────────────────────────────────────────────────────────────────
install(TARGETS logsearcher RUNTIME DESTINATION bin)
