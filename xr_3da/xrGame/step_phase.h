#pragma once

#include <math.h>

namespace step_phase
{
// Phase is in authored step cycles and increases across animation loops.
inline bool crossed(float previous, float current, float marker, bool includeStart)
{
    if (current < previous || current < marker)
        return false;
    const float cycle = floorf(current);
    float contact = cycle + marker;
    if (contact > current) contact = (cycle - 1.f) + marker;
    return contact > previous || (includeStart && contact == previous);
}

inline float fraction(float value)
{
    return value - floorf(value);
}

inline bool biped_radians(float phase, float left, float right, float& radians)
{
    const float span = fraction(right - left);
    if (span < 0.08f || span > 0.92f)
        return false; // Two feet landing together, e.g. jump-end.
    const float progress = fraction(phase - left);
    const float pi = 3.14159265f;
    radians = progress < span ? pi * progress / span : pi + pi * (progress - span) / (1.f - span);
    return true;
}
}
