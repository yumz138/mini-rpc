#include <iostream>
#include"task_queue.h"
int main() {
    int_queue q;
    q.push(1);
    q.push(2);
    q.push(3);
    std::cout << q.pop() << std::endl;
    std::cout << q.pop() << std::endl;
    std::cout << q.pop() << std::endl;
    std::cout << "empty = " << q.empty() << std::endl;
    return 0;
}
