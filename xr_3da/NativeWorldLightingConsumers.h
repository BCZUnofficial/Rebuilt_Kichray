#pragma once
#include "NativeWorldLightPasses.h"

// Scene-owned mandatory consumers for the real source lighting queues. Borrowed
// scene and its light/surface/detail owners outlive this object and every call.
class NativeWorldLightingConsumers final:public INativeWorldLightConsumers
{
public:
    explicit NativeWorldLightingConsumers(NativeWorldScene&);
    void Emissive()override;
    void SunDetails()override;
    void BeginTranslucentSun(native_sun::Cascade,const native_sun::Plan&)override;
    void BeginTranslucentSpot(NativeSceneLight&)override;
    void SpecialCasters()override;
    void SortedCasters()override;
    void Indirect(NativeSceneLight&)override;
private:
    NativeWorldScene& scene_;
};
