#pragma once
#include "NativeSceneLights.h"
struct NativeSpotPlan
{
    Fmatrix view,project,combine;
    u32 size=0,posX=0,posY=0;
    BOOL transluent=FALSE;
};
// Exact source camera/intensity/SSA adaptation. size retains the source1%
// hysteresis between calls. First native use starts from an explicit zero.
void NativeComputeSpotPlan(NativeSceneLight*,NativeSpotPlan&);
