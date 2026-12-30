#pragma once
#include "frame.h"
#include <mutex>

namespace ib {
struct Report {
    int health=0,buffer=0,clip=-1,reserve=-1,fore=-1,ulna=-1,hand=-1;
    bool separate=false;
};

// Single scene producer, device consumers at the viewmodel boundary and
// Present. Frame, timestamp and diagnostic values are committed together.
class FrameQueue {
    struct Entry { Frame f{}; double stamp=0; };
    static constexpr int capacity=3;
    Entry entries[capacity];
    Report report{};
    std::mutex lock;
    int first=0,count=0;
public:
    void push(const Frame& f,double time,const Report& details) {
        std::lock_guard guard(lock);
        if(count==capacity) { first=(first+1)%capacity; --count; }
        auto& slot=entries[(first+count)%capacity];
        slot.f.copySample(f);
        slot.stamp=time;
        report=details;
        ++count;
    }
    Report diagnostics() {
        std::lock_guard guard(lock);
        return report;
    }
    void clear() {
        std::lock_guard guard(lock);
        count=0;
    }
    bool take(Frame& out,bool latest,double now) {
        std::lock_guard guard(lock);
        if(latest && count) { first=(first+count-1)%capacity; count=1; }
        while(count) {
            auto& e=entries[first];
            first=(first+1)%capacity;
            --count;
            if(now-e.stamp<.25) { out.copySample(e.f); return true; }
        }
        return false;
    }
};
} // namespace ib
