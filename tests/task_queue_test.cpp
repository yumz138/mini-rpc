#include <iostream>
#include "task_queue.h"

void print(const int_queue &q)
{
    std::cout << q.empty() << std::endl;
    std::cout << q.front().value() << std::endl;
}
int main()
{
    int_queue q;
    q.push(1);
    q.push(2);
    q.push(3);
    std::cout << "front = " << q.front().value() << std::endl;
    if (auto v = q.pop())
        std::cout << *v << '\n'; // 有值：解引用
    else
        std::cout << "nullopt\n"; // 空
    if (auto v = q.pop())
        std::cout << *v << '\n'; // 有值：解引用
    else
        std::cout << "nullopt\n"; // 空
    if (auto v = q.pop())
        std::cout << *v << '\n'; // 有值：解引用
    else
        std::cout << "nullopt\n"; // 空
    if (auto v = q.pop())
        std::cout << *v << '\n'; // 有值：解引用
    else
        std::cout << "nullopt\n"; // 空
    std::cout << std::endl;
    std::cout << "empty = " << q.empty() << std::endl;
    return 0;
}
