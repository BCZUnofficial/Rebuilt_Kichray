#pragma once
#include "NativeWaterImpactEvent.h"

class IRender_Visual;
template <class T> struct _vector3;

extern "C" {
int __cdecl xrRender_IsOneShotParticleEffect(const char* name);
const native_water_impact::Api* __cdecl xrRender_QueryWaterImpacts();
void __cdecl xrRender_SetWaterParticleScale(IRender_Visual* visual, const _vector3<float>* origin, float scale);
void __cdecl xrRender_SetWaterPlumeGain(IRender_Visual* visual, float gain);
int __cdecl xrRender_WaterFootHeight(float x, float y, float z, float* surfaceY);
int __cdecl xrRender_WaterGrenadeSurface(float x, float y, float z, float* surfaceY);
void __cdecl xrRender_WaterStep(float x, float y, float z, float power, unsigned owner, unsigned flags);
}
