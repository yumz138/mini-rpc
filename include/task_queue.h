#pragma once
#include <cstddef>   // std::size_t
#include <deque>     // std::deque<int>
#include <mutex>     // std::mutex、std::lock_guard
#include <optional>  // std::optional<int>、std::nullopt（C++17）
#include <utility>
template <typename T>
class task_queue {
public:
    // push 不需要返回值：它唯一的产出是"元素进去了"这个副作用。
    void push(T v) {
        // 第一行就上锁。从这一行到函数结束的花括号，就是临界区。
        // "构造 lk" 这一步完成加锁；解锁由 lk 析构时自动完成（见下面 lock_guard 的解释）。
        std::lock_guard<std::mutex> lk(m);
        items.push_back(std::move(v));
        // 为什么必须锁：deque::push_back 内部要读 size、分配节点、
        // 改前后两个指针、再写 size，这一串不是原子的。
        // 两个线程同时进来会互相覆盖，链表指针错位 → 之后任何操作都可能崩。
    }

    [[nodiscard]] std::optional<T> pop() {
        std::lock_guard<std::mutex> lk(m);
        if (items.empty()) {
            return std::nullopt;
            // 空队列不是"错误"，是正常状态（线程池的工作循环每次都会遇到）。
            // 所以不用 assert、不抛异常，而是把"没有值"变成返回值的一部分。
        }
        const T v = std::move(items.front());
        // 关键顺序：先把值"拷贝"出来，再删元素。
        // 反过来（先 pop_front 再 front）就是悬空引用：
        // front() 返回的是 deque 内部节点的引用，节点被销毁后那个引用指向已释放内存 → UB。

        items.pop_front();
        return v;
        // 返回 T，函数声明是 optional<T>，T 会自动转换成"有值的 optional"。
        // 绝不能返回 const T&：锁在这一行之后立刻释放，引用从此不受保护。
    }

    [[nodiscard]] std::optional<T> front() const {
        // 注意行尾的 const。它让 this 的类型变成 const int_queue*，
        // 于是成员 m_ 变成 const std::mutex，而 lock() 是非 const 成员函数。
        // 所以 m_ 必须声明成 mutable，否则这一行编译不过（见下面的报错表）。
        std::lock_guard<std::mutex> lk(m);

        if (items.empty()) {
            return std::nullopt;
        }
        return items.front();
        // 返回的是拷贝：const 成员函数里 items_ 是 const deque，
        // items_.front() 给出 const T&，装进 optional<T> 时复制一份。
    }

    bool empty() const {
        std::lock_guard<std::mutex> lk(m);
        return items.empty();
        // "只读也要锁"：别的线程可能正在 push_back，
        // deque 的 size 字段正在被改，你读到的是撕裂的中间状态。
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lk(m);
        return items.size();
    }

private:
    mutable std::mutex m;
    // mutable = "允许在 const 成员函数里被修改"。
    // 只该给三类成员用：锁、缓存、引用计数。
    // 判据：它改的是对象的"内部记账"，不是对象的"值"。
    // 给 items_ 加 mutable 就是错的 —— 那等于允许 const 函数改队列内容。

    std::deque<T> items;
    // 选 deque 不选 vector：需要 pop_front()。
    // vector 没有 pop_front（要 O(n) 搬移），deque 两端插入删除都是 O(1)。
};
