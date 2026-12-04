#pragma once

#include <cmath>

namespace native_water
{
struct PlanarFrame
{
    unsigned frame;
    float time, planeY, nearestWater;
    Fvector eye, forward, up, sun, sunColor, hemi, ambient;
    float projX, projY, rain, wind;
    unsigned width, height;
};

// Commit only after the colour/depth target and its projection are ready.
// All thresholds are relative to that actual capture, including slow drift.
class PlanarHistory
{
    bool valid = false;
    PlanarFrame last = {};

    static float distanceSquared(const Fvector& a, const Fvector& b)
    {
        const float x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
        return x * x + y * y + z * z;
    }

public:
    void Reset() { valid = false; }
    void Commit(const PlanarFrame& state) { last = state; valid = true; }

    bool NeedsCapture(const PlanarFrame& now, bool everyFrame) const
    {
        if (!valid || now.frame < last.frame || now.time < last.time) return true;
        if (now.width != last.width || now.height != last.height ||
            std::fabs(now.planeY - last.planeY) > 0.01f) return true;
        if (now.frame == last.frame) return false;
        if (everyFrame) return true;

        const float elapsed = now.time - last.time;
        const float movement = distanceSquared(now.eye, last.eye);
        const float rotation = distanceSquared(now.forward, last.forward);
        // Bound disocclusion and roll/FOV changes even on a single-frame cut.
        const float distance = now.nearestWater < 0.f ? 0.f : now.nearestWater;
        const float allowedMove = distance < 15.f ? 0.075f + distance * 0.009f : 0.21f;
        if (movement > allowedMove * allowedMove || rotation > 0.0007f ||
            distanceSquared(now.up, last.up) > 0.0007f ||
            std::fabs(now.projX - last.projX) > 0.003f ||
            std::fabs(now.projY - last.projY) > 0.003f) return true;
        if (distanceSquared(now.sunColor, last.sunColor) > 0.0025f ||
            distanceSquared(now.hemi, last.hemi) > 0.0025f ||
            distanceSquared(now.ambient, last.ambient) > 0.0005f ||
            distanceSquared(now.sun, last.sun) > 0.0003f ||
            std::fabs(now.rain - last.rain) > 0.09f ||
            std::fabs(now.wind - last.wind) > 1.0f) return true;

        // Slow movement needs at most one update per two displayed frames.
        // Stationary weather and foliage can share across more frames.
        if (now.frame - last.frame >= 2 && (movement > 0.0004f || rotation > 0.00002f))
            return true;
        const float idlePeriod = now.wind > 0.5f || now.rain > 0.02f ? 0.18f : 0.45f;
        return elapsed >= idlePeriod;
    }
};
}
