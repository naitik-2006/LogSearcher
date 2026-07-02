cmake_minimum_required(VERSION 3.20)

# ── Fetch Google Test ────────────────────────────────────────────────────────
include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.14.0
)
# Prevent overriding the parent project's compiler/linker settings on Windows
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# ── Test targets ─────────────────────────────────────────────────────────────

# Core tests
add_executable(test_search_engine  test_search_engine.cpp)
target_link_libraries(test_search_engine PRIVATE logsearcher_core GTest::gtest_main)
add_test(NAME SearchEngine COMMAND test_search_engine)

add_executable(test_chunk_splitter test_chunk_splitter.cpp)
target_link_libraries(test_chunk_splitter PRIVATE logsearcher_core GTest::gtest_main)
add_test(NAME ChunkSplitter COMMAND test_chunk_splitter)

add_executable(test_mmap_reader    test_mmap_reader.cpp)
target_link_libraries(test_mmap_reader PRIVATE logsearcher_core GTest::gtest_main)
add_test(NAME MMapReader COMMAND test_mmap_reader)

# Pool tests
add_executable(test_mutex_pool     test_mutex_pool.cpp)
target_link_libraries(test_mutex_pool PRIVATE logsearcher_core logsearcher_pool_v1 GTest::gtest_main)
add_test(NAME MutexPool COMMAND test_mutex_pool)

add_executable(test_chase_lev_deque test_chase_lev_deque.cpp)
target_link_libraries(test_chase_lev_deque PRIVATE logsearcher_core logsearcher_pool_v2 GTest::gtest_main)
add_test(NAME ChaseLevDeque COMMAND test_chase_lev_deque)

add_executable(test_work_stealing_pool test_work_stealing_pool.cpp)
target_link_libraries(test_work_stealing_pool PRIVATE logsearcher_core logsearcher_pool_v2 GTest::gtest_main)
add_test(NAME WorkStealingPool COMMAND test_work_stealing_pool)
