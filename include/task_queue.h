#pragma once
#include<deque>
#include <optional>
class int_queue{
public:
    void push(int v){
        items.push_back(v);
    }
    [[nodiscard]]std::optional<int> pop(){
        if (items.empty()) {
            return std::nullopt;
        }
        int v = items.front();
        items.pop_front();
        return v;
    }
    [[nodiscard]]std::optional<int> front()const{
        if (items.empty()) {
            return std::nullopt;
        }
        return items.front();
    }
    bool empty()const{
        return items.empty();
    }
private:
    std::deque<int>items;
};
