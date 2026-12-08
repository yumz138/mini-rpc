#include <fcntl.h>   // open
#include <unistd.h>  // read / close
#include <cstdio>    // printf / perror

int main()
{
    // 打开一个文件。返回的 fd 就是"内核发给你的编号"，失败返回 -1
    const int fd = ::open("src/echo_server.cpp", O_RDONLY);
    if (fd < 0)
    {
        std::perror("open");   // 打印 "open: <errno 的英文解释>"
        return 1;
    }

    std::printf("拿到 fd = %d\n", fd);

    char buf[160] = {0};
    // read 把文件里的字节拷到 buf，最多 15 个
    // 返回值 ssize_t：>=0 是读到的字节数，-1 是出错
    const ssize_t n = ::read(fd, buf, 150);
    if (n < 0)
    {
        std::perror("read");
        ::close(fd);
        return 1;
    }

    std::printf("读了 %ld 个字节：%s\n", static_cast<long>(n), buf);

    ::close(fd);   // 归还这个编号
    return 0;
}
