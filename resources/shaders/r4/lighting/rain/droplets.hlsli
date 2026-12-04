#ifndef NATIVE_RAIN_DROPLETS
#define NATIVE_RAIN_DROPLETS

uint RainEventHash(uint value)
{
    uint state = value * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float4 RainEventRandom(uint seed)
{
    uint value = RainEventHash(seed);
    return float4(value & 255u, (value >> 8u) & 255u,
        (value >> 16u) & 255u, value >> 24u) * (1.0 / 255.0);
}

// Gradient of a compact convex height bump. It reaches zero continuously at
// the ellipse boundary, so a neighboring event cell needs no screen-space seam.
float2 DropBulge(float2 delta, float2 radii, float height)
{
    float2 q = delta / radii;
    float support = saturate(1.0 - dot(q, q));
    return (4.0 * height * support) * q / radii;
}

struct DropResult
{
    float2 normal;
    float coverage;
};

float DropCoverage(float2 delta, float2 radii)
{
    float2 q = delta / radii;
    return smoothstep(0.0, 0.3, saturate(1.0 - dot(q, q)));
}

DropResult GetDropResult(float2 wall_position, float2 gradient_x, float2 gradient_y,
    float time, float wind_tangent)
{
    DropResult result; result.normal = float2(0, 0); result.coverage = 0.0;
    if (!all(isfinite(wall_position)) || !all(isfinite(gradient_x)) || !all(isfinite(gradient_y)))
        return result;
    const float column_width = 0.5;
    const float row_height = 2.0;
    const float period = 2.5;
    int2 cell = int2(floor(wall_position / float2(column_width, row_height)));
    float footprint = max(length(gradient_x), length(gradient_y));
    float drift = clamp(wind_tangent * 0.02, -0.04, 0.04);
    // A head travels at most5.28m. Its source may be three2m rows above.
    // The fourth neighbor is necessary near the bottom of a completed fall.
    [unroll] for (int upper = 0; upper != 4; ++upper)
    {
        int2 source_cell = cell + int2(0, upper);
        uint cell_seed = RainEventHash(asuint(source_cell.x) * 1597334677u ^
            asuint(source_cell.y) * 3812015801u);
        float phase = float(cell_seed & 1023u) * (1.0 / 1024.0);
        float clock = time / period + phase;
        int event_id = int(floor(clock));
        float age = frac(clock) * period;
        float4 random = RainEventRandom(cell_seed ^ asuint(event_id) * 2246822519u);
        float lifetime = lerp(1.2, 2.2, random.w);
        [branch] if (age < lifetime)
        {
            float radius = lerp(0.016, 0.030, random.y);
            float speed = lerp(1.6, 2.4, random.z);
            // Wind excursion + jitter + head radius stay strictly inside a
            // half-metre column; support is zero before its boundary.
            float spawn_y = lerp(0.2, 0.9, float((cell_seed >> 16u) & 255u) / 255.0);
            float2 centre = float2((float(source_cell.x) + 0.5) * column_width +
                (random.x - 0.5) * 0.12 + drift * age,
                (float(source_cell.y) + spawn_y) * row_height - speed * age);
            float2 delta = wall_position - centre;
            float tail_length = lerp(0.08, 0.18, random.z);
            // Exact compact-support bounds: most wall pixels need no bulge math.
            [branch] if (abs(delta.x) <= radius && delta.y >= -radius * 1.35 && delta.y <= tail_length * 1.1)
            {
                float fade = smoothstep(0.0, 0.12, age) *
                    (1.0 - smoothstep(lifetime - 0.25, lifetime, age));
                // Suppress subpixel bulges instead of enlarging them into glitter.
                float coverage = smoothstep(0.25, 1.5, radius / max(footprint, 0.0001));
                float2 head = DropBulge(delta, float2(radius, radius * 1.35), radius * 0.30);
                float2 tail_centre = float2(-drift / speed, 1.0) * tail_length * 0.55;
                float2 tail = DropBulge(delta - tail_centre,
                    float2(radius * 0.28, tail_length * 0.55), radius * 0.035);
                float head_mask = DropCoverage(delta, float2(radius, radius * 1.35));
                float tail_mask = 0.65 * DropCoverage(delta - tail_centre,
                    float2(radius * 0.28, tail_length * 0.55));
                float local_mask = (1.0 - (1.0 - head_mask) * (1.0 - tail_mask)) * fade * coverage;
                result.normal += (head + tail) * fade * coverage;
                result.coverage = 1.0 - (1.0 - result.coverage) * (1.0 - local_mask);
            }
        }
    }
    return result;
}

// Kept callable for isolated normal-field diagnostics.
float2 DropNormal(float2 wall_position, float2 gradient_x, float2 gradient_y,
    float time, float wind_tangent)
{
    return GetDropResult(wall_position, gradient_x, gradient_y, time, wind_tangent).normal;
}

float3 DropSurfaceNormal(float3 authored, float3 world_dx, float3 world_dy)
{
    // D24 reconstruction supplies geometry derivatives without authored bump.
    // At depth discontinuities/degenerate triangles retain the authored normal.
    float3 geometric = cross(world_dy, world_dx);
    float area2 = dot(geometric, geometric);
    float footprint2 = max(dot(world_dx, world_dx), dot(world_dy, world_dy));
    if (!all(isfinite(geometric)) || !isfinite(footprint2) || area2 <= 1e-16 || footprint2 > 0.0144)
        return authored;
    geometric *= rsqrt(area2);
    if (dot(geometric, authored) < 0.0) geometric = -geometric;
    return geometric;
}

#endif
