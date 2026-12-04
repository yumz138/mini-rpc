cmake_minimum_required(VERSION 3.16)
project(mini_rpc LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(main src/main.cpp)

add_executable(task_queue_test tests/task_queue_test.cpp)
target_include_directories(task_queue_test PRIVATE include)
