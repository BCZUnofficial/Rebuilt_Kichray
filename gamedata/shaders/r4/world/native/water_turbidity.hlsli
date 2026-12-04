#ifndef NATIVE_WATER_TURBIDITY_HLSLI
#define NATIVE_WATER_TURBIDITY_HLSLI

Texture2D<float> water_shore_distance : register(t13);
SamplerState water_shore_sampler : register(s13);
cbuffer WaterShoreMap : register(b2)
{
    float4 water_shore_map;
};

float WaterOffshore(float2 worldXZ)
{
    float2 uv = worldXZ * water_shore_map.xy + water_shore_map.zw;
    if (any(uv < 0.0f) || any(uv > 1.0f))
        return 0.0f;
    return water_shore_distance.SampleLevel(water_shore_sampler, uv, 0);
}

float WaterSediment(float2 worldXZ)
{
    // Sample a continuous world-space field with cells about four metres wide.
    float2 grid = float2(dot(worldXZ, float2(0.21f, 0.13f)),
                         dot(worldXZ, float2(-0.13f, 0.21f)));
    uint2 cell = asuint(int2(floor(grid)));
    float2 blend = smoothstep(0.0f, 1.0f, frac(grid));
    const uint dx = 0x9e3779b9u, dz = 0x85ebca6bu;
    uint4 hash = cell.x * dx + cell.y * dz + uint4(0u, dx, dz, dx + dz);
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    float4 corners = (hash & 65535u) * (1.0f / 65535.0f);
    float2 rows = lerp(corners.xz, corners.yw, blend.x);
    return lerp(rows.x, rows.y, blend.y);
}

float WaterExtinction(float depthMetres, float offshore, float sediment, float leafCover)
{
    // Beer-Lambert transmission. The shallow contact strip stays clear and
    // successive metres of water attenuate what remains visible of the bed.
    float depth = max(0.0f, depthMetres - 0.10f);
    // Extinction is measured in half-value layers per metre. Openings in the
    // authored duckweed mask pass more bed light than the densely painted cover.
#if defined(NATIVE_WATER_CLEAR)
    float2 densityRange = float2(0.78f, 1.12f);
#elif defined(NATIVE_WATER_STUDEN)
    float2 densityRange = float2(1.25f, 1.70f);
#elif defined(NATIVE_WATER_DUCKWEED)
    float2 densityRange = lerp(float2(0.78f, 1.10f), float2(1.29f, 1.65f), leafCover);
#else
    float2 densityRange = float2(0.96f, 1.40f);
#endif
    float density = lerp(densityRange.x, densityRange.y, smoothstep(0.0f, 1.0f, offshore));
    density *= lerp(0.82f, 1.18f, sediment);
    return 1.0f - exp2(-depth * density);
}

float3 WaterSuspendedColor(float3 material, float sediment, float extinction, float leafCover)
{
    // Suspended silty water inherits the material value and its illumination.
    float value = dot(material, float3(0.30f, 0.59f, 0.11f));
#if defined(NATIVE_WATER_CLEAR)
    float3 tint = float3(0.73f, 1.01f, 0.91f);
    float weight = 0.12f + 0.32f * sediment + 0.15f * extinction;
#elif defined(NATIVE_WATER_STUDEN)
    float3 tint = float3(0.90f, 0.95f, 0.63f);
    float weight = 0.28f + 0.35f * sediment + 0.16f * extinction;
#elif defined(NATIVE_WATER_DUCKWEED)
    float3 tint = float3(0.76f, 0.94f, 0.70f);
    float weight = (0.28f + 0.30f * sediment + 0.12f * extinction) * (1.0f - 0.80f * leafCover);
#else
    float3 tint = float3(0.92f, 0.86f, 0.61f);
    float weight = 0.28f + 0.46f * sediment;
#endif
    return lerp(material, value * tint, weight);
}

float4 WaterScatter(float4 surface, float3 body, float extinction)
{
    // The surface uses straight alpha. Only the transmitted fraction passes
    // through the turbid layer; the surface reflection and GGX stay above it.
    float scatter = (1.0f - surface.a) * extinction;
    float alpha = surface.a + scatter;
    return float4(lerp(surface.rgb, body, scatter / max(alpha, 1e-5f)), alpha);
}

#endif
