#include <atomic>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

#include "thread_pool.h"

int main() {
    // ---------- 1. 基本功能：100 个任务全部执行 ----------
    std::atomic<int> counter{0};        // atomic：多线程 ++ 不会丢
    {
        ThreadPool pool(4);
        for (int i = 0; i < 100; ++i) {
            pool.submit([&counter] { ++counter; });
        }
    }   // 离开作用域 → 析构 → close + join → 100 个任务全部跑完
    std::cout << "done = " << counter.load() << '\n';

    // ---------- 2. 多线程提交：4 个生产者 × 250 = 1000 ----------
    std::atomic<int> counter2{0};
    {
        ThreadPool pool(4);
        std::vector<std::thread> producers;
        for (int p = 0; p < 4; ++p) {
            producers.emplace_back([&pool, &counter2] {
                for (int i = 0; i < 250; ++i) {
                    pool.submit([&counter2] { ++counter2; });
                }
            });
        }
        for (auto& t : producers) {
            t.join();
        }
    }
    std::cout << "done2 = " << counter2.load() << '\n';

    // ---------- 3. 任务抛异常，进程不能死 ----------
    {
        ThreadPool pool(2);
        pool.submit([] { throw std::runtime_error("task failed"); });
        pool.submit([] { std::cout << "another task ran\n"; });
    }
    std::cout << "pool survived\n";

    // ---------- 4. 空闲时 worker 应当睡着，不烧 CPU ----------
    {
        ThreadPool pool(4);
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
    std::cout << "idle ok\n";

    return 0;
}
// cmake -S . -B build && cmake --build build -j
// ./build/thread_pool_test
