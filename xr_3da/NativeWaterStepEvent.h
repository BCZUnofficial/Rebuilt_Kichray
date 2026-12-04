#pragma once

namespace native_water_step
{
enum Flags
{
    ViewActor = 1u,
    RightFoot = 2u,
    LiquidMaterial = 4u
};

// The position is the supporting surface under the authored foot contact.
typedef void (__cdecl *Notify)(float x, float y, float z, float power, unsigned owner, unsigned flags);
}
