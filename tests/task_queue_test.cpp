#include <iostream>
#include <string>
#include <thread>   // std::thread
#include "task_queue.h"

// 参数是 const 引用 —— 这是一个"编译期检查器"。
// const int_queue& 只能调用 const 成员函数；
// 如果 empty() / front() 忘了标 const，这个函数一编译就报 discards qualifiers。
// 它自己从不被 cout 观察，作用是让编译器替我验证 const 正确性。
static void print_const(const task_queue<int>& q){
    const auto head = q.front();
    std::cout << "const empty = " << q.empty()
              << " front = " << (head ? std::to_string(*head) : std::string("nullopt"))
              << std::endl;
}

int main() {
    task_queue<int> q;
    q.push(1);
    q.push(2);
    q.push(3);

    const auto head = q.front();
    std::cout << "front = " << head.value() << '\n';
    // .value()：有值就返回，空的就抛 std::bad_optional_access。
    // 测试里坚持用 .value() 而不是 *head，因为 * 在空 optional 上是 UB（不报错、不抛异常）。

    for (int i = 0; i < 4; ++i) {
        if (const auto v = q.pop()) {     // optional 的 operator bool：有值 = true
            std::cout << v.value() << '\n';
        } else {
            std::cout << "nullopt\n";
        }
    }
    std::cout << std::endl;
    std::cout << "empty = " << q.empty() << '\n';
    print_const(q);
    task_queue<int> cq;
    constexpr int k_per_Thread = 10000;
    const auto producer = [&cq](){
        for(int i = 0;i < k_per_Thread; ++i){
            cq.push(i);
        }
    };
    std::thread t1(producer);
    std::thread t2(producer);
    t1.join();
    t2.join();
    int count = 0;
    while(cq.pop().has_value()){
        ++count;
    }
    std::cout << "count = " << count << std::endl;
    return 0;
}
