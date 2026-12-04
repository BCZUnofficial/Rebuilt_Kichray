#pragma once
#include "NativeWaterImpactEvent.h"
#include <mutex>

namespace native_water {
struct Impact {
    native_water_impact::Vec3 start, end;
    unsigned kind, flags, timeMs;
};
struct Impacts {
    Impact events[128];
    unsigned count=0;
};

class ImpactQueue {
    std::mutex mutex_;
    Impacts pending_;
public:
    void Push(const Impact& event) {
        std::lock_guard<std::mutex> lock(mutex_);
        if(pending_.count < sizeof(pending_.events)/sizeof(pending_.events[0])) {
            pending_.events[pending_.count++]=event;
        } else if(event.flags) {
            // Surface contacts take priority over extra submerged trail segments.
            for(unsigned i=0; i<pending_.count; ++i)
                if(!pending_.events[i].flags) { pending_.events[i]=event; break; }
        }
    }
    void Take(Impacts& batch) {
        std::lock_guard<std::mutex> lock(mutex_);
        batch.count=pending_.count;
        for(unsigned i=0;i<batch.count;++i) batch.events[i]=pending_.events[i];
        pending_.count=0;
    }
    void Clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_.count=0;
    }
};
ImpactQueue& WaterImpacts();
}
