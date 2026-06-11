add_executable(tests
    test_task_queue.cpp
    test_thread_pool.cpp
    test_scheduler.cpp
)

target_link_libraries(tests PRIVATE
    thread_pool_lib
    GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(tests)
