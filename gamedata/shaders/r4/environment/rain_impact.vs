#include "rain_impact.hlsli"
#include "rain_particle_visibility.hlsli"

struct Instance
{
    float4 hit : POSITION;
    float4 axis_seed : NORMAL;
};

ImpactPixel main(Instance input, uint vertex : SV_VertexID)
{
    const uint sides = 16;
    const float tau = 6.28318531;
    ImpactPixel o = (ImpactPixel)0;
    // All vertices of an inactive part clip together.
    o.p = float4(0, 0, -1, 1);
    float3 center = input.hit.xyz;
    if (RainParticleCovered(center,true)) return o;
    float time = input.hit.w;
    float3 n = input.axis_seed.xyz;
    float seed = input.axis_seed.w;
    uint width, height;
    impact_position.GetDimensions(width, height);
    float2 size = float2(width, height);
    float2 raster = float2(1, -1) / size;
    float4 clip_hit = mul(float4(center, 1), wvp);
    if (clip_hit.w <= 0.02) return o;
    float2 hit_uv = (clip_hit.xy / clip_hit.w + raster) * float2(0.5, -0.5) + 0.5;
    float wet = 0.0;
    if (all(hit_uv >= 0.0) && all(hit_uv < 1.0))
    {
        int2 pixel = int2(hit_uv * size);
        // The collision mesh and asphalt can differ slightly. Align this hit
        // with the same visible floor, never with a nearer intervening object.
        float z = impact_position.Load(int3(pixel, 0)).z;
        if (z > 0.0 && abs(z - clip_hit.w) < 0.065)
        {
            wet = smoothstep(0.025, 0.32, WaterAmount(pixel));
            center += (center - rain_eye.xyz) * ((z - clip_hit.w) / clip_hit.w);
        }
    }

    float3 axis = abs(n.y) < 0.88 ? float3(0, 1, 0) : float3(0, 0, 1);
    float3 u = normalize(cross(axis, n));
    float3 v = cross(n, u);
    float distance_fade = 1.0 - smoothstep(4.9, 6.0, length(center - rain_eye.xyz));
    float variation = lerp(0.86, 1.14, seed);
    float3 world = center;
    if (vertex < 4 * sides)
    {
        if (wet <= 0.0) return o;
        uint part = vertex / (2 * sides); // 0 raised rim, 1 outward ring
        uint local = vertex % (2 * sides);
        float edge = float(local & 1u);
        float angle = tau * (float(local / 2) / float(sides) + seed);
        float s, c;
        sincos(angle, s, c);
        float3 radial = u * c + v * s;
        o.part = part;
        if (part == 0u)
        {
            float phase = saturate(time / 0.145);
            if (phase >= 1.0) return o;
            float crest = 4.0 * phase * (1.0 - phase);
            float tip = 0.72 + 0.28 * cos(6.0 * angle + seed * tau);
            float r = (0.008 + 0.025 * phase + edge * 0.013 * crest) * variation;
            world += radial * r + n * (0.002 + edge * 0.039 * variation * crest * tip);
            o.normal = normalize(radial + n * (0.35 + edge * 0.25));
            o.opacity = wet * distance_fade * crest;
        }
        else
        {
            float radius = (0.008 + time * 0.34) * variation;
            float band = (0.003 + 0.004 * saturate(time / 0.45)) * variation;
            world += radial * (radius + band * (2.0 * edge - 1.0)) + n * 0.003;
            o.normal = normalize(n + radial * (2.0 * edge - 1.0) * 0.7);
            o.opacity = wet * distance_fade * smoothstep(0.0, 0.045, time)
                * (1.0 - smoothstep(0.17, 0.55, time));
        }
        o.profile = float2(edge, 0);
    }
    else
    {
        uint bead = (vertex - 4 * sides) / 4;
        float h = frac(seed * 7.17 + float(bead) * 0.618034);
        float launch = lerp(0.0, 0.014, h);
        float t = time - launch;
        float life = lerp(0.18, 0.265, frac(h * 8.231));
        if (t <= 0 || t >= life) return o;
        float a = tau * (seed + float(bead) * 0.25 + 0.10 * (h - 0.5));
        float s, c;
        sincos(a, s, c);
        float3 lateral = u * c + v * s;
        float3 velocity = lateral * lerp(0.21, 0.48, h) + n * lerp(0.88, 1.38, frac(h * 3.6));
        float3 arc = velocity * t - float3(0, 4.9 * t * t, 0);
        if (dot(arc, n) < 0.0) return o;
        world += arc;
        float3 eye = normalize(rain_eye.xyz - world);
        float3 velocity_now = velocity - float3(0, 9.8 * t, 0);
        float3 across = cross(velocity_now, eye);
        if (dot(across, across) < 1e-5)
            across = cross(abs(eye.y) < 0.9 ? float3(0, 1, 0) : float3(0, 0, 1), eye);
        across = normalize(across);
        float3 along = cross(eye, across);
        float2 corner = float2(vertex & 1u, (vertex >> 1u) & 1u) * 2.0 - 1.0;
        float r = lerp(0.004, 0.008, frac(h * 4.73));
        world += r * (corner.x * across + corner.y * along * (1.0 + 0.5 * length(velocity_now)));
        o.part = 2u;
        o.normal = normalize(eye + 0.85 * (corner.x * across + corner.y * along));
        o.opacity = distance_fade * smoothstep(0.0, 0.012, t) * (1.0 - smoothstep(0.75 * life, life, t));
        o.profile = corner;
    }
    o.world = world;
    o.p = mul(float4(world, 1), wvp);
    o.p.xy += raster * o.p.w;
    return o;
}
