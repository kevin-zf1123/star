#pragma once
#include <functional>
#include <deque>
namespace paintman {
// Owners with explicit Close survive failed publication. A retry never repeats
// the export operation, only the unfinished owner closes in acquisition order.
class NativeOwnerCloseQueue {
    std::deque<std::function<void()>> pending_;
public:
    void add(std::function<void()> close){pending_.push_back(std::move(close));}
    void flush(){while(!pending_.empty()){pending_.front()();pending_.pop_front();}}
    bool empty()const noexcept{return pending_.empty();}
};
}
