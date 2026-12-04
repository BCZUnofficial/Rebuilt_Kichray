#ifndef R4_WATER_SHORE_FOAM
#define R4_WATER_SHORE_FOAM

// Set to 0 for still water. Only the clear-water material opts into this layer.
#ifndef WATER_ENABLE_SHORE_FOAM
#define WATER_ENABLE_SHORE_FOAM 1
#endif

#if WATER_ENABLE_SHORE_FOAM && WATER_ENABLE_SOFT_SHORE && defined(NATIVE_WATER_CLEAR) && !defined(NATIVE_WATER_DISTORT)
#include "native/water_turbidity.hlsli"

float WaterShoreFoamCoverage(float2 xz, float depth, float offshore, float footprint,
    float agitation, float3 phase)
{
    // The winding line follows a shallow depth contour. Groups of bubbles
    // fragment it along the bank and drift a few centimetres with the swell.
    float3 crests = cos(phase);
    float crest = smoothstep(0.12f, 0.62f, dot(crests, float3(0.52f, 0.31f, 0.17f)));
    float coverage = 0.0f;
    [branch] if (crest > 0.0f && agitation > 0.0f)
    {
        float wave = sin(phase.x);
        float2 moving = xz + 0.055f * float2(wave, sin(phase.y));
        float patch = WaterSediment(moving * 4.2f + float2(11.7f, -6.2f));
        float bubbles = WaterSediment(moving * 29.0f + float2(-5.1f, 9.4f));
        float runup = 0.16f + 0.07f*(patch - 0.5f) + 0.044f*(bubbles - 0.5f) + 0.031f*wave;
        float band = 1.0f - smoothstep(0.009f, 0.043f, abs(depth - runup));
        float broken = smoothstep(0.43f, 0.65f, patch + 0.25f*(bubbles - 0.5f));
        float edge = 1.0f - smoothstep(0.35f, 1.50f, offshore * 16.0f);
        float resolved = 1.0f - smoothstep(0.025f, 0.10f, footprint);
        coverage = 0.53f * agitation * crest * band * broken * edge * resolved;
    }
    return coverage;
}

float4 WaterApplyShoreFoam(float4 surface, WaterShore shore, vf input, float offshore)
{
    float3 world = float3(input.v2point) + eye_position.xyz;
    float footprint = max(length(ddx(world.xz)), length(ddy(world.xz)));
    float wind = length(water_weather.yz);
    float rain = WaterRainAmount();
    float agitation = smoothstep(0.14f, 0.70f, max(wind, 0.46f * rain));
    if (!shore.hasBed || shore.depthMetres <= 0.045f || shore.depthMetres >= 0.30f ||
        offshore >= (1.50f / 16.0f) || footprint >= 0.10f || agitation <= 0.0f)
        return surface;
    float2 uv = world.xz * water_shore_map.xy + water_shore_map.zw;
    if (any(water_shore_map.xy <= 0.0f) || any(uv < 0.0f) || any(uv > 1.0f)) return surface;

    // A covered part of an outdoor pond gets no breaking crest. Without a
    // current rain atlas the baked sky exposure still supports wind-driven foam.
    float openSky = smoothstep(0.04f, 0.28f, input.c0.a);
    float3 projection = WaterRainProjectionAt(world);
    if (WaterRainCoversProjection(projection))
        openSky *= water_rain_depth.SampleCmpLevelZero(water_rain_compare, projection.xy, projection.z);
    else
        agitation = smoothstep(0.14f, 0.70f, wind);

    float3 phase = WaterWavePhases(world.xz, water_wave_phase.xyz);
    float cover = WaterShoreFoamCoverage(world.xz, shore.depthMetres, offshore, footprint, agitation * openSky, phase);
    if (cover <= 0.0f) return surface;
    float3 litFoam = float3(0.60f, 0.64f, 0.60f) * (2.0f * max(float3(input.c0.rgb), 0.0f));
    // Coverage over a straight-alpha surface; soft water fades the composed
    // result once at the actual shoreline after this layer.
    float alpha = surface.a + cover * (1.0f - surface.a);
    return float4(lerp(surface.rgb, litFoam, cover / max(alpha, 1e-6f)), alpha);
}
#endif
#endif
