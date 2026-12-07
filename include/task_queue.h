#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <mutex>
#include <optional>
#include <utility>

template <typename T>
class task_queue {
public:
    void push(T v) {
        {
            std::lock_guard<std::mutex> lk(m_);
            items_.push_back(std::move(v));
        }                          // 先解锁
        not_empty_.notify_one();    // 再通知：一个任务只需要一个消费者
    }

    // 非阻塞：队列空立刻返回 nullopt。老接口，保持不变。
    [[nodiscard]] std::optional<T> pop() {
        std::lock_guard<std::mutex> lk(m_);
        if (items_.empty()) {
            return std::nullopt;
        }
        return take_front_locked();
    }

    // 阻塞：没数据就睡。返回 nullopt 表示"已关闭且空"，调用方可以退出了。
    [[nodiscard]] std::optional<T> wait_pop() {
        std::unique_lock<std::mutex> lk(m_);   // 必须 unique_lock：wait 要中途解锁

        // 带谓词：醒来先复查。closed_ 也算"可以走了"，否则关闭后 worker 永远醒不来
        not_empty_.wait(lk, [this] { return !items_.empty() || closed_; });

        if (items_.empty()) {
            return std::nullopt;               // 只可能是 closed_ 且空
        }
        return take_front_locked();
    }

    // 关闭：不再接受"新的消费"，但已入队的任务还能被取走（drain 语义）
    void close() {
        {
            std::lock_guard<std::mutex> lk(m_);
            closed_ = true;
        }
        not_empty_.notify_all();               // 所有睡着的消费者都要醒来退出
    }

    [[nodiscard]] std::optional<T> front() const {
        std::lock_guard<std::mutex> lk(m_);
        if (items_.empty()) {
            return std::nullopt;
        }
        return items_.front();
    }

    bool empty() const {
        std::lock_guard<std::mutex> lk(m_);
        return items_.empty();
    }

    std::size_t size() const {
        std::lock_guard<std::mutex> lk(m_);
        return items_.size();
    }

private:
    // 前提：调用者已持锁。把队首元素移出来并删除。
    T take_front_locked() {
        T v = std::move(items_.front());
        items_.pop_front();
        return v;
    }

    mutable std::mutex m_;
    std::condition_variable not_empty_;
    std::deque<T> items_;
    bool closed_ = false;
};
