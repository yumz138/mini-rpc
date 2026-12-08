// src/echo_server.cpp
// v0：单线程、阻塞式 TCP echo 服务器。
//
// 【这个程序在内核眼里到底做了什么】
//   socket()  -> 在内核里建一个"套接字对象"，并给你一个文件描述符（就是个 int 编号）
//   bind()    -> 告诉内核：这个套接字用 (0.0.0.0, 9000) 这个地址
//   listen()  -> 把套接字切换到"被动模式"，此后内核替你完成 TCP 三次握手
//   accept()  -> 从内核的"已完成连接队列"里取出一个，返回一个**新的**文件描述符
//   recv()    -> 从新 fd 的接收缓冲区里拷数据到用户态
//   send()    -> 把用户态数据拷进新 fd 的发送缓冲区，剩下的内核负责
//   close()   -> 发起四次挥手，释放这个 fd
//
// 【一句话记住】进程只跟"文件描述符"打交道，TCP 的全部可靠传输（重传、排序、拥塞控制）
// 都是内核在做。你写的是"读文件/写文件"，只不过对端在网络另一头。
//
// 【编译与运行】
//   g++ -std=c++17 -Wall -Wextra -g src/echo_server.cpp -o build/echo_server
//   ./build/echo_server
//   # 另一个终端：
//   exec 3<>/dev/tcp/127.0.0.1/9000
//   printf 'hello\n' >&3
//   read -r line <&3      # 应打印 hello
//   exec 3<&-

// ============================ 头文件：每个都不能少 ============================
// 这四个是 POSIX 网络编程的核心头，注意它们都是 C 头文件（不带 .h 的 <cxxx> 是 C++ 包装）。
// 在 C++ 里直接包含 C 头是标准做法（<sys/socket.h> 之类没有 C++ 版本）。

#include <arpa/inet.h>  // inet_ntop：把 32 位二进制 IP 转成 "127.0.0.1" 这种字符串；INET_ADDRSTRLEN
#include <netinet/in.h> // sockaddr_in 结构体定义、htons/htonl/ntohs、INADDR_ANY、in_port_t
#include <sys/socket.h> // socket / bind / listen / accept / recv / send / setsockopt 的函数声明
#include <unistd.h>     // close()——注意 Linux 上 socket 也是"文件"，关它用的是 close 不是 closesocket

#include <cerrno>  // errno：全局错误码。系统调用失败返回 -1 时，由内核写进这个变量
#include <cstddef> // std::size_t（无符号，表示长度）
#include <cstdint> // std::uint16_t（16 位无符号，端口号正好是 16 位）
#include <cstdio>  // std::printf / std::perror（perror 会自己读 errno 并翻译成英文描述）

// ============================ 匿名 namespace ============================
// 匿名 namespace 里的东西有"内部链接"（internal linkage）：只在本 .cpp 可见，
// 链接器看不到这个名字。作用等于 C 里的 static 函数，可以避免多个 .cpp 里
// 出现同名函数时链接期"重复定义"（ODR 违规）。
namespace
{
    // constexpr = 编译期常量。它在编译时就能算出值，因此可以放进需要"常量表达式"的地方
    // （比如数组长度、模板参数）。普通的 const int 也常常能，但 constexpr 是明确 guarantee。
    // 命名带 k 前缀是 Google C++ 风格，用一眼区分"常量"和"变量"。
    constexpr int kPort = 9000;   // 监听端口。1024 以下是特权端口，普通用户 bind 会 EACCES
    constexpr int kBacklog = 128; // accept 队列上限，详见下面 listen() 那一段
    constexpr std::size_t kBufSize = 8; // 单次 recv 的缓冲区大小。4KB 是经验值，约等于一个内存页

    // ======================== send_all：把 send 包成一个"一定发完"的函数 ========================
    //
    // 【为什么需要它】send() 的返回值语义是「**已拷进内核发送缓冲区**的字节数」，
    // 不是「对端已收到的字节数」。发送缓冲区大小有限（默认几十 KB 到几 MB），
    // 你让它发 100KB，它可能只收下 8KB 就返回 8192。这叫"部分写"（partial write）。
    // 所以必须循环，直到 len 字节全部交给内核。
    //
    // 【MSG_NOSIGNAL 是什么】TCP 连接有一端已经关闭（收到 RST）时，你继续 send，
    // 内核会给本进程发 SIGPIPE 信号。SIGPIPE 的**默认动作是终止进程**——
    // 不是返回错误，是整个服务器进程当场死掉。
    // 加上 MSG_NOSIGNAL 后，内核改成返回 -1 并令 errno = EPIPE，我们才有机会处理。
    // 另一种等价做法是全局 signal(SIGPIPE, SIG_IGN)，但那是进程级"一刀切"，不够局部。
    //
    // 【参数】fd：目标 socket；data：首字节；len：要发的总字节数。
    // 【返回】true = 全部交给内核；false = 出错了（调用方负责决定要不要断开这个连接）。
    bool send_all(int fd, const char *data, std::size_t len)
    {
        // sent 记录"已经成功交给内核的字节数"。用 size_t（无符号），因为它只增不减、永不为负。
        std::size_t sent = 0;

        // 只要还没发完就继续
        while (sent < len)
        {
            // data + sent：跳过已经发出去的部分，从下一个字节开始
            // len - sent ：还剩多少要发
            // 返回类型 ssize_t 是"有符号的 size_t"，因为它可能是 -1（错误）
            const ssize_t n = ::send(fd, data + sent, len - sent, MSG_NOSIGNAL);

            // 正常情况：n 是这次实际交给内核的字节数，可能小于请求量（部分写）
            if (n > 0)
            {
                // static_cast：把 ssize_t 转成 size_t。这里 n > 0 已经保证安全，
                // 但编译器不知道——它不允许"有符号→无符号"的隐式转换不带警告。
                sent += static_cast<std::size_t>(n);
                continue; // 回去检查是否发完了
            }

            // n == -1 且有 errno。EINTR = "被信号打断"：
            // 进程收到信号时，正在阻塞的系统调用会被中断，返回 -1 并令 errno = EINTR。
            // 这不是真错误，数据一个字节都没发出去，重试即可。
            if (n < 0 && errno == EINTR)
            {
                continue;
            }

            // 其余错误：EPIPE（对端已关闭）、ECONNRESET（被 RST 重置）、EAGAIN（非阻塞且缓冲区满）等。
            // 这里一律当"这个连接没救了"处理，由调用方 break 出去。
            return false;
        }

        return true; // len 个字节全部交给内核了
    }
} // namespace

int main()
{
    // ======================== 1. socket()：在内核里创建套接字 ========================
    //
    // 三个参数：(地址族, 套接字类型, 协议)
    //   AF_INET     = IPv4 地址族（AF_INET6 是 IPv6，AF_UNIX 是本机进程间通信）
    //   SOCK_STREAM = 面向连接的字节流（这就是 TCP）
    //   SOCK_DGRAM  = 数据报（那是 UDP）
    //   第三个参数 0 = "由前两个自动推导协议"。AF_INET + SOCK_STREAM 唯一对应 IPPROTO_TCP，
    //   所以填 0 即可；显式写 IPPROTO_TCP 也等价，但填 0 更常见。
    //
    // 返回：一个非负 int，即文件描述符（fd）。它是进程 fd 表里的索引，
    // 内核在里面存了"这个 fd 对应哪个 socket 对象"的映射。
    // 失败返回 -1，原因常见：EMFILE（本进程 fd 用完）、ENFILE（全系统 fd 用完）、
    // EAFNOSUPPORT（地址族不支持，比如内核没编进 IPv4）。
    // const：这个 fd 的值从创建到结束都不会变（不会"变成另一个 fd"），标 const 促使编译器帮你查错。
    const int listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0)
    {
        // perror 会输出 "socket: Cannot allocate memory" 这种形式：
        // 前缀是你给的字符串，冒号后面是 strerror(errno) 的结果。
        // 比 printf("%d", errno) 友好得多，而且不用自己维护错误码表。
        std::perror("socket");
        return 1; // 返回非 0 表示失败，shell 里 echo $? 能看到
    }

    // ======================== 2. setsockopt：允许端口复用 ========================
    //
    // 【为什么需要】TCP 连接正常关闭时，主动关闭的那一端会进入 TIME_WAIT 状态，
    // 停留 2*MSL（Linux 上 MSL = 30 秒，所以约 60 秒）。这期间那个 (IP, 端口) 组合
    // 还被内核"占着"，防止旧连接的迟到报文被误当成新连接的。
    // 你用 Ctrl-C 杀掉服务器，它作为主动关闭方就留下 TIME_WAIT，立刻重启就会：
    //     bind: Address already in use
    // SO_REUSEADDR 让 bind 可以无视这个残留状态。
    //
    // 【必须放在 bind 之前】这个选项是给"下一次 bind"用的，bind 之后再设就没意义了。
    //
    // 【参数为什么是 void* + 长度】setsockopt 是通用接口，不同选项的值类型不同
    // （int、结构体、字符串都有），只能用"裸内存地址 + 字节数"来描述。
    // 这里传 int 就配 sizeof(int)。
    //
    // 【SOL_SOCKET】表示"这一层是通用 socket 层选项"，不是 TCP 层（TCP 层用 IPPROTO_TCP）。
    int yes = 1; // 必须是个变量：要取它的地址 &yes，字面量 1 没有地址
    if (::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) < 0)
    {
        std::perror("setsockopt");
        ::close(listen_fd); // 出错前创建的资源要手动释放，否则 fd 泄漏
        return 1;
    }

    // ======================== 3. 准备地址结构体 ========================
    //
    // sockaddr_in 是 IPv4 专用的地址结构，布局（Linux 上共 16 字节）：
    //   sin_family (2) | sin_port (2) | sin_addr (4) | sin_zero (8，填充用)
    // 那个 8 字节的 sin_zero 存在的唯一目的是"让 sockaddr_in 和通用的 sockaddr 一样大"，
    // 好让 bind/accept 用同一套接口处理各种地址族。
    //
    // 末尾的 {} 是**值初始化**：把整个结构体所有字节清零（含 sin_zero）。
    // 如果只写 sockaddr_in addr; 那就是"默认初始化"，内容是不确定的栈垃圾。
    // bind 虽然只用前 8 字节，但把垃圾留在结构体里是纯粹的隐患
    // （有些 API 会 memcmp 整个结构体，比如比较两个地址是否相同时）。
    sockaddr_in addr{};

    // 地址族必须和 socket() 的第一个参数一致。填错的话 bind 会失败，errno = EAFNOSUPPORT。
    addr.sin_family = AF_INET;

    // ---- htons：这是整个网络编程最容易出错的一行 ----
    //
    // 【字节序问题】同一个 16 位整数 9000（即 0x2328），在不同 CPU 上的内存布局不同：
    //   x86（小端）：内存里是 [0x28, 0x23]，低字节在前
    //   大端机器   ：内存里是 [0x23, 0x28]，高字节在前
    // 网络协议规定**一律用大端**传输，这叫"网络字节序"。
    //
    // 【不转换会怎样】内核会把 sockaddr_in.sin_port 的那两个字节**按大端**解释。
    // 小端机器上你写 9000，内存里是 [0x28, 0x23]，内核读成大端就是 0x2823 = 10275。
    // 于是程序"成功"监听了 10275 端口，你还以为自己在 9000 上，客户端永远连不上。
    // 注意：这个 bug **不报错、不崩、编译无警告**，是最难查的一类。
    //
    // htons = host to network, short（16 位）。在 x86 上它就是"交换两个字节"。
    // 反方向用 ntohs（network to host），下面打印对端端口会用到。
    // static_cast<uint16_t>：kPort 是 int，显式转成 16 位说明"端口就该是 16 位"。
    // 不加也能编（隐式转换），但显式写出来读者一眼知道这里是有意为之。
    addr.sin_port = htons(static_cast<std::uint16_t>(kPort));

    // ---- 监听哪个 IP ----
    //
    // INADDR_ANY 就是 0.0.0.0，含义是"本机所有网卡都接受连接"。
    // 三种写法的区别：
    //   0.0.0.0    → 所有网卡（包括以后新插的），服务器通常用这个
    //   127.0.0.1  → 只能本机访问，外部（包括 WSL 外面的 Windows）连不进来
    //   192.168.x.x→ 只监听那一块网卡
    //
    // htonl = host to network, long（32 位）。IP 也是 4 字节整数，同样要转。
    // 这里 htonl(0) 结果还是 0，转换"没用"——但写出来是为了和上面的 htons 对称，
    // 也避免以后把 INADDR_ANY 换成具体地址时忘了转。
    addr.sin_addr.s_addr = htonl(INADDR_ANY);

    // ======================== 4. bind：把地址绑到 socket 上 ========================
    //
    // 【bind 干了什么】把 (IP, 端口) 这个组合登记给内核，对 (0.0.0.0, 9000) 的入站连接
    // 从此交给这个 socket。TCP 用四元组 (源IP, 源端口, 目的IP, 目的端口) 区分连接，
    // 服务器只知道后两个，前两个要等 accept 时才知道。
    // 不 bind 直接 listen 也行，内核会随机分配端口——但客户端不知道你监听在哪，
    // 所以服务器必须显式 bind。
    //
    // 【报错】最常见的 errno = EADDRINUSE（端口被占用，见上面第 2 段的 TIME_WAIT）；
    // 其次是 EACCES（端口 < 1024 且不是 root）、EADDRNOTAVAIL（IP 不属于本机）。
    //
    // 【为什么必须 reinterpret_cast】bind 的签名是 1980 年代定的：
    //     int bind(int, const struct sockaddr*, socklen_t);
    // 只认 sockaddr*——一个只有 sa_family 字段的"通用基类"。
    // 而 sockaddr_in 在 C 里跟它**没有任何继承关系**（C 没有继承），
    // 只是"前 2 个字节恰好都是 family"这一约定，靠强转骗过类型系统。
    // 所以这里的强转是 POSIX 的历史包袱，不是我们写错。
    // 同样因为长度：sockaddr_in 和 sockaddr 都是 16 字节，所以 sizeof(addr) 直接能传。
    if (::bind(listen_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0)
    {
        std::perror("bind");
        ::close(listen_fd);
        return 1;
    }

    // ======================== 5. listen：切换到被动模式 ========================
    //
    // 【状态变化】socket() 造出来的 fd 默认是"主动"的，设计用途是去 connect 别人。
    // listen() 之后它变成"被动 socket"，内核开始两件事：
    //   ① 收到 SYN 就回 SYN+ACK，替你做三次握手
    //   ② 握手完成的连接放进"accept 队列"，等你的 accept() 来取
    //
    // 【backlog 到底是什么】最容易误解的一个参数。它的准确含义是：
    // 「**已完成三次握手、正等着被 accept 取走**的连接队列（accept queue）的长度上限」。
    // 它不是 SYN 队列的长度（那个由 /proc/sys/net/ipv4/tcp_max_syn_backlog 控制）。
    // 而且 Linux 实际取 min(backlog, /proc/sys/net/core/somaxconn)，somaxconn 默认 4096 或 128，
    // 所以填 128 只是个"够用"的值，填 5 你压力测试时就会看到连接被丢。
    //
    // 【不调 listen 就 accept 会怎样】accept 返回 -1，errno = EINVAL。
    // 因为此时 socket 根本不在监听状态，没有队列可取。
    if (::listen(listen_fd, kBacklog) < 0)
    {
        std::perror("listen");
        ::close(listen_fd);
        return 1;
    }

    // 【为什么这两行能立刻看到】stdout 连到终端时是"行缓冲"，遇到 \n 就刷出。
    // 如果重定向到文件（./echo_server > log.txt），那就变成"块缓冲"（通常 4KB 才刷一次），
    // 你会以为程序卡住了。那种情况要么加 fflush(stdout)，要么用 std::endl、要么 stderr。
    std::printf("echo server listening on 0.0.0.0:%d\n", kPort);
    std::printf("test: exec 3<>/dev/tcp/127.0.0.1/9000   (另开一个终端)\n");

    // ======================== 6. 主循环：一次服务一个客户端 ========================
    //
    // for(;;) 就是死循环（等价 while(true)）。服务器进程永远不会自己退出，
    // 只能被信号杀死（Ctrl-C = SIGINT）或被外部 kill。
    for (;;)
    {
        // peer 用来"接住"对端的地址。accept 成功后会把它填好。
        // 同样必须 {} 清零：虽然 accept 会覆盖它，但万一 accept 部分失败，
        // 后面 inet_ntop 读的就是垃圾。
        sockaddr_in peer{};

        // 【socklen_t 为什么必须是变量、还得传地址】
        // accept 的第三个参数是"值-结果"参数（in-out）：
        //   进来时：你告诉内核"我给你的缓冲区有多大"（输入）
        //   出去时：内核告诉你"我实际写了多少字节"（输出）
        // 因为要回写，所以必须传地址。直接写 accept(fd, p, sizeof(peer)) 编译不过。
        // 传完之后 peer_len 一般还是 16，但如果对方是 IPv6 就会变成 28 之类。
        socklen_t peer_len = sizeof(peer);

        // 【accept 是这里唯一的阻塞点】
        // 如果 accept 队列为空，进程就睡在这里，不占 CPU。
        // 一旦有连接进来，内核唤醒它，返回一个**全新的 fd**。
        //
        // 【核心概念：listen_fd 和 conn_fd 是两个不同的东西】
        //   listen_fd：只负责"接客"。它没有数据流，你对它 recv/send 是错误的。
        //   conn_fd  ：本客户端的专属 fd，代表一条具体的 TCP 连接，收发数据全靠它。
        // 一个服务器可以只用一个 listen_fd + N 个 conn_fd（N = 并发连接数）。
        // 后面的线程池版本，就是把每个 conn_fd 连同它的读写逻辑丢进任务队列。
        const int conn_fd = ::accept(listen_fd, reinterpret_cast<sockaddr *>(&peer), &peer_len);

        if (conn_fd < 0)
        {
            // EINTR：被信号打断（比如调试器 attach、SIGCHLD）。不是错误，重试。
            if (errno == EINTR)
            {
                continue;
            }

            // 其他错误：EMFILE（本进程 fd 用完了，几乎肯定是哪里漏了 close）、
            // ECONNABORTED（客户端在握手后立刻放弃）、ENFILE（系统级 fd 用尽）。
            // 【关键设计】打印日志但**不 return**：单个连接出问题不该让整个服务停摆。
            // 这是"容错粒度"——错误要隔离在尽可能小的范围里。第 0 周线程池里
            // 用 try/catch 兜住 worker 线程，是同一个思路。
            std::perror("accept");
            continue;
        }

        // ---- 打印对端信息：二进制 IP → 可读字符串 ----
        // INET_ADDRSTRLEN = 16，刚好够 "255.255.255.255" + '\0'。
        // ={0} 清零，避免 inet_ntop 失败时打印出垃圾。
        char ip[INET_ADDRSTRLEN] = {0};

        // inet_ntop 参数：(地址族, 源地址指针, 输出缓冲, 缓冲大小)
        // 为什么不用 inet_ntoa：它返回的是指向**函数内部静态缓冲区**的指针，
        // 不可重入、多线程下会被覆盖。inet_ntop 是它的线程安全替代品。
        ::inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));

        // peer.sin_port 是网络字节序，要先 ntohs 转回主机字节序才能打印。
        // 不转就会打印出 10275 这种"看起来像端口但其实是字节颠倒"的数字。
        //
        // %u 要的是 unsigned int，而 ntohs 返回 uint16_t（在可变参数里会被提升成 int），
        // 所以显式 static_cast<unsigned>。不加的话 gcc 的 -Wformat 会警告类型不匹配。
        std::printf("client connected: %s:%u\n", ip, static_cast<unsigned>(ntohs(peer.sin_port)));
        // ======================== 7. echo 循环：陪这个客户端聊到它断开 ========================
        //
        // buf 定义在循环内：每个连接复用自己的 4KB 栈缓冲区。
        // 4KB 放在栈上没问题（默认栈 8MB），但别在递归里这么干。
        char buf[kBufSize];

        for (;;)
        {
            // 【recv 的语义】把内核接收缓冲区里的数据拷到 buf，最多 sizeof(buf) 字节。
            // 返回值三态，必须全部处理，这是网络编程的头号考点：
            //   n > 0  ：收到了 n 个字节（可能少于你请求的量，TCP 是字节流不是消息）
            //   n == 0 ：对端**有序关闭**（发了 FIN）。这不是"暂时没数据"！
            //   n == -1：出错，看 errno（ECONNRESET = 被 RST 重置，EINTR = 被信号打断）
            //
            // 【为什么不可能是"暂时没数据"】这是**阻塞**socket：
            // 缓冲区没数据时，recv 直接让线程睡眠，根本不会返回。
            // 只有非阻塞 socket 才会返回 -1 且 errno = EAGAIN/EWOULDBLOCK。
            // 很多人把 0 当成"没数据，再等等"，结果就是死循环刷 CPU。
            const ssize_t n = ::recv(conn_fd, buf, sizeof(buf), 0);

            // ssize_t 是"有符号的 size_t"。为什么系统调用都用它：
            // 既要能表示"字节数"（非负），又要能表示 -1（错误）。用无符号就表示不了 -1 了。
            // 这是 C/C++ 里"unsigned 用来表示长度"和"需要 -1 表示错误"之间的经典冲突。

            if (n > 0)
            {
                std::printf("recv %zd bytes\n", n);
                // 收到多少就回多少。注意这里**不需要攒够一整条消息**再回：
                // echo 服务对"消息边界"没有要求，对端收到的只要是一模一样的字节流就行。
                // 这就是为什么 v0 可以先不处理粘包/半包。
                // 等第 2 周做协议解析（长度前缀 + JSON/protobuf）时，
                // 就必须自己维护一个接收缓冲区来切分消息——那是另一种复杂度。
                if (!send_all(conn_fd, buf, static_cast<std::size_t>(n)))
                {
                    // 发不出去 = 对端已经断了（EPIPE / ECONNRESET）。
                    // 这个连接没救了，打印原因后跳出，去接下一个客户端。
                    std::perror("send");
                    break;
                }
                continue; // 继续等这个客户端的下一批数据
            }

            if (n == 0)
            {
                // 对端正常关闭（客户端 close 了 fd，内核发出 FIN，我们收到后 recv 返回 0）。
                // 这是"优雅退出"路径，不是错误，不需要 perror。
                std::printf("client closed\n");
                break;
            }

            // 走到这里说明 n == -1
            if (errno == EINTR)
            {
                continue; // 被信号打断，什么都没读到，重试
            }

            // 其他错误：ECONNRESET（对端进程崩溃/被 kill -9，内核发 RST）、
            // ETIMEDOUT（连接超时）等。都按"这个连接结束"处理。
            std::perror("recv");
            break;
        }

        // 【必须 close】
        // 每 accept 一次就多占一个 fd，不关的话每来一个客户端漏一个。
        // 进程 fd 上限用 ulimit -n 看（常见 1024），漏满之后 accept 返回 -1，
        // errno = EMFILE，服务看起来"活着"但再也接不了新连接——这类 bug 极其隐蔽。
        // close 会触发四次挥手（如果本端还没关的话），并释放这个 fd 编号。
        //
        // 这里用 close 而非 ::close：两者在这个文件里等价（没有同名成员/局部函数）。
        // 平时写 ::close 更明确，能防止将来有人在某个 namespace 里塞了个同名函数。
        close(conn_fd);
    }

    // ======================== 收尾（实际执行不到）========================
    // 上面是死循环，只有被信号杀死才会离开。Ctrl-C 发的是 SIGINT，
    // 默认动作是终止进程，内核会回收该进程所有 fd（包括 listen_fd），
    // 所以这里不写"优雅退出"也不会泄漏。
    // 真要优雅退出（处理完手头连接再退），得用 signal handler 改个标志位，
    // 让 accept 返回 EINTR 后检查标志并 break——那是第 3 周之后的事。
    close(listen_fd);
    return 0;
}
