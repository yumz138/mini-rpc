cmake_minimum_required(VERSION 3.16)
project(mini_rpc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(main src/main.cpp)
add_executable(task_queue_test tests/task_queue_test.cpp)
target_include_directories(task_queue_test PRIVATE include)
find_package(Threads REQUIRED)                                  # 找到系统线程库（Linux 上是 pthread）
target_link_libraries(task_queue_test PRIVATE Threads::Threads) # 把线程库链到你的测试目标上
