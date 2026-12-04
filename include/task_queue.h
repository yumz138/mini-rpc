#pragma once
#include<deque>
class int_queue{
public:
    void push(int v){
        items.push_back(v);
    }
    int pop(){
        int v = items.front();
        items.pop_front();
        return v;
    }
    bool empty(){
        return items.empty();
    }
private:
    std::deque<int>items;
};
