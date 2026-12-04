#ifndef NATIVE_RAIN_PUDDLE_RIPPLES
#define NATIVE_RAIN_PUDDLE_RIPPLES

#include "flow.hlsli"

// Two slices through smooth scalar height fields. Time changes the shape at
// each world-space point without translating the XZ plane. The horizontal
// derivatives give both the dimples and their rounded shoulders one normal.
float2 PuddleRainSlope(float2 xz, float time, float footprint, float density)
{
    const float coarse_scale = 4.8;
    const float fine_scale = 10.5;
    float2 resolved = 1.0 - smoothstep(0.18, 0.65, footprint * float2(coarse_scale, fine_scale));
    if (density <= 0.0 || resolved.x <= 0.0) return 0.0;

    // 768 units along a single axis is an exact period of the simplex
    // lattice used by RainFlowNoiseGradient. Wrap the clock, not the surface.
    float2 phase = frac(time * (float2(2.15, 3.85) / 768.0)) * 768.0;
    float3 coarse = float3(xz.x * coarse_scale, phase.x, xz.y * coarse_scale);
    float2 slope = (-0.042 * resolved.x) * RainFlowNoiseGradient(coarse).xz;
    [branch] if (resolved.y > 0.0)
    {
        const float2 u = float2(0.8, 0.6);
        const float2 v = float2(-0.6, 0.8);
        float2 rotated = float2(dot(xz, u), dot(xz, v)) * fine_scale;
        float3 fine = float3(rotated, phase.y) + float3(19.25, 37.75, 8.5);
        float2 local = RainFlowNoiseGradient(fine).xy;
        slope -= (0.024 * resolved.y) * (local.x * u + local.y * v);
    }
    return slope * density * smoothstep(0.0, 0.9, density);
}

// Signed normal tilt across a compact ring crest. Both the value and its
// slope reach zero at the edge, so separate wave packets can overlap.
float PuddleCrestSlope(float offset)
{
    float edge = saturate(1.0 - offset * offset);
    return offset * edge * edge;
}

float2 PuddleRipples(float2 position, float2 world_dx, float2 world_dy,
                     float time, float rain, float shore_distance)
{
    const float spacing = 0.53;
    float2 grid = position / spacing;
    int2 first = int2(floor(grid - 0.5));
    float2 local = (grid - float2(first)) * spacing;
    float2 gradient = 0.0;

    // Four nearby cells cover the entire packet even with jittered centres.
    // Each cell has its own clock, and gets a new impact position each period.
    [loop] for (int i = 0; i < 4; ++i)
    {
        int2 step = int2(i & 1, i >> 1);
        int2 cell = first + step;
        uint seed = RainEventHash(asuint(cell.x) * 1597334677u ^ asuint(cell.y) * 3812015801u);
        float frequency = lerp(0.76, 1.18, float(seed & 255u) / 255.0);
        float clock = time * frequency + float((seed >> 8u) & 1023u) / 1024.0;
        float age = frac(clock) / frequency;
        float4 random = RainEventRandom(seed ^ asuint(int(floor(clock))) * 2246822519u);
        float life = lerp(0.51, 0.72, random.z);
        if (age >= life) continue;

        float2 impact = (float2(step) + lerp(0.14, 0.86, random.xy)) * spacing;
        float2 delta = local - impact;
        float speed = lerp(0.28, 0.36, random.w);
        float radius = age * speed;
        float width = lerp(0.019, 0.030, random.z);
        float outer = radius + width;
        float inner = max(0.0, radius - 3.35 * width);
        float dist2 = dot(delta, delta);
        if (dist2 > outer * outer || dist2 < inner * inner) continue;

        float dist = sqrt(dist2);
        float2 direction = delta / max(dist, 0.001);
        // Only the pixel footprint along the radius blurs a circular crest.
        float footprint = abs(dot(direction, world_dx)) + abs(dot(direction, world_dy));
        float resolved = 1.0 - smoothstep(0.45 * width, 1.8 * width, footprint);
        // Keep impacts in standing water. Both incident waves die out softly
        // near a shallow bank instead of originating on the adjacent ground.
        float bank = smoothstep(dist - 0.015, dist + 0.020, shore_distance);
        float strength = smoothstep(0.0, 0.07, age) * (1.0 - smoothstep(0.31 * life, life, age));
        float intensity = smoothstep(0.62 * random.z, 0.62 * random.z + 0.20, rain);
        float x = (dist - radius) / width;
        float wave = PuddleCrestSlope(x) + 0.44 * PuddleCrestSlope((x + 2.35) / 0.90);
        gradient += direction * (0.69 * wave * strength * resolved * bank * intensity * rain);
    }
    return gradient;
}
#endif
