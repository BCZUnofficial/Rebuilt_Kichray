#pragma once
#include "NativeWaterStepEvent.h"
#include <mutex>

namespace native_water {
struct StepContact {
    float x, y, z, power;
    unsigned owner, flags, timeMs;
};
struct StepContacts {
    StepContact contacts[64];
    unsigned count=0;
};

// The game DLL may report contacts before the renderer starts preparing a view.
// Store values only. No borrowed game objects cross the DLL boundary.
class StepQueue {
    std::mutex guard_;
    StepContacts pending_{};
public:
    void Push(const StepContact& event) {
        std::lock_guard<std::mutex> lock(guard_);
        if(pending_.count < 64) { pending_.contacts[pending_.count++]=event; return; }
        if(event.flags & native_water_step::ViewActor) {
            for(unsigned i=0;i<pending_.count;++i) {
                if(!(pending_.contacts[i].flags & native_water_step::ViewActor)) {
                    pending_.contacts[i]=event;
                    return;
                }
            }
        }
    }
    void Take(StepContacts& output) {
        std::lock_guard<std::mutex> lock(guard_);
        output.count=pending_.count;
        for(unsigned i=0;i<output.count;++i) output.contacts[i]=pending_.contacts[i];
        pending_.count=0;
    }
    void Clear() {
        std::lock_guard<std::mutex> lock(guard_);
        pending_.count=0;
    }
};
// Defined in the R4 module that owns both the exported producer and consumer.
StepQueue& WaterSteps();
inline void ClearSteps() { WaterSteps().Clear(); }
}
