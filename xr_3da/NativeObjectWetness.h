#pragma once
#include "NativeRainMath.h"

namespace native_rain
{
// Persistent object film. Exposure has already been applied to EffectiveRain;
// applying the visible-rain floor to that product would wet covered objects.
struct ObjectWetness
{
    bool initialized = false;
    float value = 0;
    void Seed(float global_wetness, float exposure)
    {
        initialized = true;
        value = Density(global_wetness) * Density(exposure);
    }
    float UpdateEffective(float effective_rain, float delta)
    {
        if (!initialized) return 0;
        const float rain = Density(effective_rain);
        const float dt = !Finite(delta) || delta <= 0 ? 0 : (delta > .25f ? .25f : delta);
        if (rain > 0)
            value += (1.f - value) * (1.f - ::expf(-dt * rain / 6.f));
        else
            value *= ::expf(-dt / 60.f);
        value = Density(value);
        if (rain == 0 && value < .0001f) value = 0;
        return value;
    }
};
}
