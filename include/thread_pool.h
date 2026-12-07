#pragma once

#include <cstddef>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

#include "task_queue.h"

class ThreadPool {
public:
    // explicit：禁止 std::size_t 隐式转换成 ThreadPool 对象
    // 默认线程数 = 硬件并发数（CPU 核数）；为 0 时兜底成 1
    explicit ThreadPool(std::size_t worker_count = std::thread::hardware_concurrency()) {
        if (worker_count == 0) {
            worker_count = 1;
        }
        workers_.reserve(worker_count);
        for (std::size_t i = 0; i < worker_count; ++i) {
            // 构造即启动；lambda 捕获 this，所以线程能访问 tasks_
            workers_.emplace_back([this] { worker_loop(); });
        }
    }

    ~ThreadPool() {
        tasks_.close();                 // ① 不再接新任务，并唤醒所有 worker
        for (auto& t : workers_) {
            if (t.joinable()) {
                t.join();               // ② 等每个 worker 把剩余任务跑完再退出
            }
        }
    }

    // 线程和锁都不可拷贝，所以线程池也不可拷贝
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;

    void submit(std::function<void()> task) {
        tasks_.push(std::move(task));   // 类型擦除后统一成一种类型，才能进同一个队列
    }

private:
    void worker_loop() {
        while (true) {
            auto task = tasks_.wait_pop();
            if (!task) {
                return;                 // 已关闭且队列空 → 线程正常退出
            }
            try {
                (*task)();
            } catch (...) {
                // 任务里的异常绝不能逃出线程：
                // 异常从线程函数逃出去 → std::terminate → 整个进程死
            }
        }
    }

    // ⚠️ 声明顺序有讲究：tasks_ 必须在 workers_ 之前。
    // 成员析构顺序是声明的逆序，这样先销毁 workers_ 再销毁 tasks_ 才安全。
    task_queue<std::function<void()>> tasks_;
    std::vector<std::thread> workers_;
};
