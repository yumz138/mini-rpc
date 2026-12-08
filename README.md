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

**`echo_server` — 单线程阻塞 TCP 服务器（v0）**
- 完整链路：`socket` → `setsockopt(SO_REUSEADDR)` → `bind` → `listen` → `accept` → `recv`/`send` → `close`
- `send_all` 循环处理部分写；`MSG_NOSIGNAL` 让对端异常断开时返回 `EPIPE` 而不是被 `SIGPIPE` 杀掉进程
- `recv` 三态全处理：`> 0` 数据 / `0` 对端关闭 / `-1` 错误（`EINTR` 重试）
- 一次只服务一个客户端，这是有意为之：先确认收发正确，再谈并发模型

## 进行中

- v1：`accept` 之后把每个 `conn_fd` 的读循环交给 `ThreadPool`，支持多客户端并发
- v2：epoll 事件循环
- 之后：长度前缀协议、protobuf 编解码、RPC 调用链

## 构建

```bash
cmake -S . -B build
cmake --build build -j
```

## 测试

```bash
./build/task_queue_test     # 队列功能 + const 正确性 + 两线程各 1 万次操作
./build/thread_pool_test    # 线程池功能 + 异常隔离 + 空闲 CPU
./build/fd_demo             # 用 open/read/close 建立「文件描述符」概念
```

## 运行 echo 服务器

```bash
./build/echo_server
```

另开一个终端：

```bash
exec 3<>/dev/tcp/127.0.0.1/9000
printf 'hello world this is a long line\n' >&3   # 32 字节
head -c 32 <&3 > /tmp/echoed.txt
wc -c /tmp/echoed.txt                            # 32
exec 3<&-
```

把 `src/echo_server.cpp` 的 `kBufSize` 改成 8 再跑，服务端会打印 4 次 `recv 8 bytes`——这是 TCP
「字节流、不保证消息边界」最直接的证据，也是后面必须用长度前缀的根本原因。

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
- **先单线程阻塞，再加并发**：一次只引入一个新概念。阻塞版跑通之前不谈 epoll，否则出问题时无法判断是网络层还是并发层的错。

## 目录结构

```
include/task_queue.h      线程安全阻塞队列
include/thread_pool.h     固定大小线程池
src/echo_server.cpp       单线程阻塞 TCP 服务器（v0）
tests/                    各组件测试 + fd 演示
CMakeLists.txt            构建配置
```
