// src/echo_server.cpp
// v1：线程池版 TCP echo 服务器。
//
// v0 的问题：一个客户端连着不说话，整个服务就卡死在 recv 里，别人连上来也没人理。
// v1 的解法：主线程只负责 accept，把「服务这个连接的读循环」当成一个任务丢进线程池，
//            由 worker 线程去阻塞。这样主线程立刻回去 accept 下一个。
//
// 完整链路：
//   main 线程： socket → bind → listen → accept ──┬─→ submit(任务) ──→ 回去 accept
//                                                 │
//   worker 线程：                                  └─→ serve_client(conn_fd) → close(conn_fd)

#include <arpa/inet.h>   // inet_ntop / INET_ADDRSTRLEN
#include <netinet/in.h>  // sockaddr_in / htons / ntohs / INADDR_ANY
#include <sys/socket.h>  // socket / bind / listen / accept / recv / send / setsockopt
#include <unistd.h>      // close

#include <cerrno>   // errno / EINTR / EPIPE
#include <cstddef>  // std::size_t
#include <cstdint>  // std::uint16_t
#include <cstdio>   // std::printf / std::perror

#include "thread_pool.h"  // 第 0 周写的那个固定大小线程池

namespace
{
    constexpr int kPort = 9000;
    constexpr int kBacklog = 128;

    // 故意保持 8：让「TCP 是字节流」这件事一直可见。等做性能测试时再调大。
    constexpr std::size_t kBufSize = 8;

    // worker 数量。每个正在被服务的连接会占住一个 worker（因为它阻塞在 recv 里），
    // 所以这个数字 = 同时能被服务的客户端上限。先写死 4，方便做「占满」实验。
    constexpr std::size_t kWorkerCount = 4;

    // send 不保证一次写完，必须循环到全部交给内核。
    // MSG_NOSIGNAL：对端已关闭时不触发 SIGPIPE（那个默认会杀掉整个进程），改为返回 -1 + EPIPE。
    bool send_all(int fd, const char *data, std::size_t len)
    {
        std::size_t sent = 0;
        while (sent < len)
        {
            const ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);
            if (n > 0)
            {
                sent += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && errno == EINTR)
            {
                continue;
            }
            return false;
        }
        return true;
    }

    // ============================ 一个连接的完整生命周期 ============================
    // 这个函数就是 v0 里那段内层 for(;;)。抽成独立函数有两个理由：
    //   ① 主循环里只剩「accept + submit」两件事，一眼看得懂
    //   ② 它有了名字，日志和报错里能说清「哪一段出的事」
    //
    // 参数 conn_fd 传值（int 是 4 字节，拷贝成本可以忽略），函数结束时由它负责 close。
    // 谁 accept 谁负责关，是这套模型里必须守住的规矩，否则一定漏 fd。
    void serve_client(int conn_fd)
    {
        char buf[kBufSize];

        for (;;)
        {
            const ssize_t n = ::recv(conn_fd, buf, sizeof(buf), 0);

            if (n > 0)
            {
                // 日志里带 conn_fd：多个 worker 同时打日志时，你能分清哪一行属于哪个连接。
                std::printf("[conn %d] recv %zd bytes\n", conn_fd, n);

                if (!send_all(conn_fd, buf, static_cast<std::size_t>(n)))
                {
                    std::perror("[worker] send");  // 对端已断（EPIPE / ECONNRESET）
                    break;
                }
                continue;
            }

            if (n == 0)
            {
                std::printf("[conn %d] closed\n", conn_fd);  // 对端有序关闭（FIN）
                break;
            }

            // n == -1
            if (errno == EINTR)
            {
                continue;  // 被信号打断，重试
            }
            std::perror("[worker] recv");
            break;
        }

        // 必须关。哪怕上面是 break 出来的，也要走到这里。
        ::close(conn_fd);
    }
} // namespace

int main()
{
    // ---------------- 1. 开门营业（和 v0 完全一样） ----------------
    const int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0)
    {
        std::perror("socket");
        return 1;
    }

    int yes = 1;
    if (::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0)
    {
        std::perror("setsockopt");
        ::close(listen_fd);
        return 1;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<std::uint16_t>(kPort));
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    if (::bind(listen_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0)
    {
        std::perror("bind");
        ::close(listen_fd);
        return 1;
    }

    if (::listen(listen_fd, kBacklog) < 0)
    {
        std::perror("listen");
        ::close(listen_fd);
        return 1;
    }

    // ---------------- 2. 起线程池 ----------------
    // 【必须放在 for 循环外面】放里面的话，每轮 accept 都会新建一批线程、再销毁一批，
    // 开销巨大而且任务会被反复打断。
    //
    // 【构造即启动】ThreadPool 的构造函数里就把 N 个 worker 线程跑起来了，
    // 这时候它们都阻塞在 wait_pop() 上，不占 CPU。
    ThreadPool pool(kWorkerCount);

    std::printf("echo server (thread pool, %zu workers) listening on 0.0.0.0:%d\n",
                kWorkerCount, kPort);
    std::printf("test: exec 3<>/dev/tcp/127.0.0.1/9000   (另开一个终端)\n");

    // ---------------- 3. 只负责接客 ----------------
    for (;;)
    {
        sockaddr_in peer{};
        socklen_t peer_len = sizeof(peer);

        const int conn_fd = ::accept(listen_fd, reinterpret_cast<sockaddr *>(&peer), &peer_len);
        if (conn_fd < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            // EMFILE（fd 用尽）会在这里出现。它通常意味着有地方漏了 close。
            std::perror("accept");
            continue;
        }

        char ip[INET_ADDRSTRLEN] = {0};
        ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
        std::printf("client connected: %s:%u -> conn_fd %d\n",
                    ip, static_cast<unsigned>(ntohs(peer.sin_port)), conn_fd);

        // ============================ 关键的一行 ============================
        //
        // 【[conn_fd] 是按值捕获】把 conn_fd 这个**数字**复制一份存进 lambda。
        // 为什么不能用 [&conn_fd]（按引用）：
        //   conn_fd 是 for 循环里的局部变量，每一轮结束就销毁、下一轮重新创建。
        //   而 lambda 可能在这之后才被 worker 执行——那时引用指向的已经是下一轮的变量，
        //   甚至那块栈已经被别的数据覆盖。这叫悬空引用，是最难查的一类 bug：
        //   代码能跑、偶尔出错、错得莫名其妙。
        //   int 只有 4 字节，按值拷贝的代价可以忽略，没有任何理由用引用。
        //
        // 【submit 收的是 std::function<void()>】lambda 被"类型擦除"成统一的函数对象，
        //   这样不同签名的任务才能塞进同一个队列。擦除的代价是一次堆分配 +
        //   一次间接调用，对 IO 密集的服务可以接受。
        //
        // 【这一行之后立刻往下走】submit 只是把任务放进队列、唤醒一个 worker，不会等它跑完。
        //   主线程马上回到 accept，所以主循环转得飞快。
        pool.submit([conn_fd] { serve_client(conn_fd); });
    }

    // 走不到这里：上面是死循环。Ctrl-C 时进程被杀，pool 的析构不会执行，
    // 但内核会回收所有 fd 和线程，所以不写优雅退出也不会泄漏。
    ::close(listen_fd);
    return 0;
}
// cmake -S . -B build && cmake --build build -j
// ./build/echo_server
