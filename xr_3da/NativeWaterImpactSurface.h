#pragma once
#include "NativeWaterImpactEvent.h"

namespace native_water
{
bool FootHeight(float x,float y,float z,float& surfaceY);
bool ImpactSubmerged(float x,float y,float z);
bool ImpactSurfaceAbove(float x,float y,float z,float& surfaceY);
bool GrenadeSurfaceHeight(float x,float y,float z,float& surfaceY);
unsigned ImpactTrace(const native_water_impact::Vec3& from,const native_water_impact::Vec3& to,
                     native_water_impact::Span* spans,unsigned capacity);
}
