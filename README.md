# mini-rpc

基于 C++17 的 RPC 框架（进行中）。

## 已完成

**`task_queue<T>` — 线程安全阻塞队列**
- 类模板，支持任意元素类型（`int`、`std::function<void()>` 等）
- `std::optional` 表达「空队列」语义，避免调用方 `check-then-act` 竞态
- `close()` 支持优雅关闭：已入队的元素仍可被取走（drain），取空后才让消费者退出
- `wait_pop()` 用带谓词的 `wait`，同时处理虚假唤醒、任务被抢走、关闭退出

**`ThreadPool` — 固定 N 个 worker 的线程池**
- 任务以 `std::function<void()>` 提交，类型擦除后统一入队
- 空闲时靠 `condition_variable` 等待，CPU 占用 0%
- 析构时先 `close()` 再 `join()`，已提交任务不丢失
- worker 循环内 `try/catch(...)`，任务异常不逃出线程

## 进行中

- 阻塞式 TCP echo server（socket / accept / recv / send）
- epoll 事件循环、protobuf 编解码、RPC 调用链

## 构建

```bash
cmake -S . -B build
cmake --build build -j
```

## 测试

```bash
./build/task_queue_test     # 队列功能 + const 正确性 + 两线程各 1 万次操作
./build/thread_pool_test    # 线程池功能 + 异常隔离 + 空闲 CPU
```

## 并发正确性

```bash
g++ -std=c++17 -Iinclude -fsanitize=thread -g -O1 \
    tests/thread_pool_test.cpp -o /tmp/tp_tsan -pthread
/tmp/tp_tsan
```

ThreadSanitizer 无 data race 报告。

## 设计取舍

- **队列而不是裸 `deque` + 锁**：把锁和条件变量收进队列内部，对外只暴露行为，避免调用方绕过保护。
- **`optional` 而不是哨兵值**：空状态由类型系统表达，编译期就要求调用方处理。
- **固定线程数而不是动态扩缩**：先保证正确和可测，扩缩容留到压测之后再谈。
- **`close()` + `join()` 而不是 `detach()`**：进程退出时任务必须跑完，不能被强杀。

## 目录结构

```
include/task_queue.h      线程安全阻塞队列
include/thread_pool.h     固定大小线程池
tests/                    两个组件的测试
src/main.cpp              入口（占位）
```
