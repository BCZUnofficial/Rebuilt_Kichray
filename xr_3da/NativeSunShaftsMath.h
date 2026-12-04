#pragma once
// DX11-only volumetric sunlight policy. No engine/device ownership or clock gate.
// The directional factor follows X-Ray 1.6 accum_volumetric_sun.ps.
#include <cmath>

namespace native_sun_shafts
{
constexpr unsigned RaySamples = 40;
constexpr float NearDepth = .3f;
constexpr float MaxDistance = 180.f;
constexpr float HudDepth = .020001f;

inline bool Finite(float value) { return std::isfinite(value) != 0; }
inline bool FiniteRange(const float* values, unsigned count)
{
    if (!values) return false;
    for (unsigned i = 0; i < count; ++i)
        if (!Finite(values[i])) return false;
    return true;
}

struct Input
{
    bool enabled = false, sun_enabled = false;
    float intensity = 0;
    float sun_color[3] = {};
    float sun_direction_eye[3] = {};
    float far_plane = 0, projection_x = 0, projection_y = 0;
};
struct Prepared
{
    float intensity = 0, ray_far = 0;
    float inverse_projection[2] = {};
    float sun_color[3] = {};
};

inline bool Prepare(const Input& input, Prepared& output)
{
    output = Prepared{};
    if (!input.enabled || !input.sun_enabled || !Finite(input.intensity) ||
        input.intensity <= 0 || !FiniteRange(input.sun_color, 3) ||
        !FiniteRange(input.sun_direction_eye, 3) || !Finite(input.far_plane) ||
        input.far_plane <= NearDepth || !Finite(input.projection_x) ||
        !Finite(input.projection_y) || input.projection_x <= .000001f ||
        input.projection_y <= .000001f)
        return false;

    float color_max = 0, direction_max = 0;
    for (unsigned color_index = 0; color_index < 3; ++color_index)
    {
        if (input.sun_color[color_index] < 0) return false;
        if (input.sun_color[color_index] > color_max) color_max = input.sun_color[color_index];
        const float component = input.sun_direction_eye[color_index];
        const float magnitude = component < 0 ? -component : component;
        if (magnitude > direction_max) direction_max = magnitude;
    }
    if (color_max <= 0 || direction_max <= 0) return false;

    // Scale before normalization: extreme finite inputs cannot overflow length.
    float length_squared = 0;
    for (unsigned length_index = 0; length_index < 3; ++length_index)
    {
        const float component = input.sun_direction_eye[length_index] / direction_max;
        length_squared += component * component;
    }
    float direction_z = (input.sun_direction_eye[2] / direction_max) /
        ::sqrtf(length_squared);
    direction_z = direction_z < -1.f ? -1.f : (direction_z > 1.f ? 1.f : direction_z);
    const float strength = input.intensity > 2.f ? 2.f : input.intensity;
    const float intensity = strength * (.6f - .4f * direction_z);
    if (!Finite(intensity) || intensity <= 0 || !Finite(color_max * intensity))
        return false;

    output.intensity = intensity;
    output.ray_far = input.far_plane < MaxDistance ? input.far_plane : MaxDistance;
    output.inverse_projection[0] = 1.f / input.projection_x;
    output.inverse_projection[1] = 1.f / input.projection_y;
    for (unsigned copy_index = 0; copy_index < 3; ++copy_index)
        output.sun_color[copy_index] = input.sun_color[copy_index];
    return true;
}
}
