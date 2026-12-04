#pragma once
#include "NativeRainMath.h"

namespace native_rain
{
// Exposed standing water shares the environment's simulation clock with wet film.
// The rain pass maps this fill fraction to the footprint of each patch.
struct PuddleWater
{
    float value = 0.f;

    void Update(float density, float delta)
    {
        if (!Finite(delta) || delta <= 0.f)
            return;
        const float dt = delta > .25f ? .25f : delta;
        const float rain = EffectiveRain(density);
        if (rain > 0.f)
            value = Density(value + dt * rain / 55.f);
        else if (value > 0.f)
        {
            // Three times the wet-film evaporation time constant. The small
            // drainage term brings the final trace continuously to zero.
            const float drainage = .002f;
            value = Density((value + drainage) * ::expf(-dt / 180.f) - drainage);
        }
    }
};
}
