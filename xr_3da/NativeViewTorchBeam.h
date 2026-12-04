#pragma once
#include "NativeSceneLights.h"

// All three float4s must start zeroed. The current actor can drop or switch
// their torch at any time, so the render passes keep only its numeric state.
inline void NativeViewTorchBeam(float (&position_range)[4],float (&direction_cos)[4],float (&color)[4])
{
    auto* light=static_cast<NativeSceneLight*>(ViewEntityTorchLight());
    if(!light || !light->get_active() || light->flags.type!=IRender_Light::SPOT || light->range<=EPS_S)return;
    CopyMemory(position_range,&light->position,3*sizeof(float));
    position_range[3]=1.f/light->range;
    CopyMemory(direction_cos,&light->direction,3*sizeof(float));
    direction_cos[3]=_cos(.5f*light->cone);
    CopyMemory(color,&light->color.r,3*sizeof(float));
}
