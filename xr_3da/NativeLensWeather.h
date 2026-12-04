#pragma once
#include "Environment.h"
#include "NativeLensDrops.h"

// Both rain and a splash from a foot retain the weather light at arrival.
inline native_rain::LensDropLight NativeLensDaylight(const CEnvDescriptor& env)
{
    return {
        native_rain::Density(.45f*env.hemi_color.x + .45f*env.fog_color.x + .10f*env.ambient.x),
        native_rain::Density(.45f*env.hemi_color.y + .45f*env.fog_color.y + .10f*env.ambient.y),
        native_rain::Density(.45f*env.hemi_color.z + .45f*env.fog_color.z + .10f*env.ambient.z),
        0.f
    };
}
