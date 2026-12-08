cmake_minimum_required(VERSION 3.16)
project(mini_rpc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(task_queue_test tests/task_queue_test.cpp)
target_include_directories(task_queue_test PRIVATE include)
find_package(Threads REQUIRED)                                  # 找到系统线程库（Linux 上是 pthread）
target_link_libraries(task_queue_test PRIVATE Threads::Threads) # 把线程库链到你的测试目标上
add_executable(thread_pool_test tests/thread_pool_test.cpp)
target_include_directories(thread_pool_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(thread_pool_test PRIVATE Threads::Threads)
add_executable(echo_server src/echo_server.cpp)
target_include_directories(echo_server PRIVATE include)
add_executable(fd_demo tests/fd_demo.cpp)
