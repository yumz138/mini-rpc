#pragma once
#include<deque>
class int_queue{
public:
    void push(int v);
    int pop();
    bool empty();
private:
    std::deque<int>items;
};
void int_queue::push(int v){
    items.push_back(v);
}
int int_queue::pop(){
    int v = items.front();
    items.pop_front();
    return v;
}
bool int_queue::empty(){
    return items.empty();
}
