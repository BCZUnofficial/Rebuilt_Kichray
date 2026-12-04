#ifndef R4_WATER_RAIN_FIELD
#define R4_WATER_RAIN_FIELD
#include "r4/shared/water_detail_config.hlsli"
#include "r4/shared/water_rain_exposure.hlsli"
// Integer hash: stable for negative world cells, no trigonometric hashing.
uint WaterHash(uint x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

// dY/dXZ on the actual surface plane, used to sample the whole ring at its impact.
float2 WaterRainHeightSlope(float3 n)
{
    return abs(n.y)>1e-6f*max(max(abs(n.x),abs(n.z)),1e-12f) ? -n.xz/n.y : float2(0,0);
}

struct WaterRainImpact
{
    float2 center;
    float phase, gate;
};

WaterRainImpact WaterRainEvent(int2 cell, float time, uint epochBase, uint layerCycles)
{
    uint h = WaterHash(asuint(cell.x) * 0x9e3779b9u ^ asuint(cell.y) * 0x85ebca6bu ^ layerCycles);
    float beat = time + float(h & 65535u) * (1.0f / 65536.0f);
    uint event = (epochBase + uint(floor(beat))) & 0x00ffffffu;
    uint bits = WaterHash(h ^ (event * 0x27d4eb2du));
    // Separate bits from the same impact choose its centre and rain threshold.
    float2 rnd = float2(bits & 1023u, (bits >> 10) & 1023u) * (1.0f/1024.0f);
    WaterRainImpact impact;
    impact.center = float2(cell) + 0.5f + (rnd - 0.5f) * 0.76f;
    impact.phase = frac(beat);
    impact.gate = float(bits >> 20) * (1.0f/4096.0f);
    return impact;
}

float2 WaterRainCell(float2 p, int2 cell, float time, uint epochBase, uint layerCycles,
                     float amount, float dryPhase, float3 world, float2 heightSlope, float invScale)
{
    WaterRainImpact impact = WaterRainEvent(cell, time, epochBase, layerCycles);
    float2 delta = p - impact.center;
    float d2 = dot(delta, delta);
    const float width = 0.080f;
    if (d2 >= 0.55f * 0.55f) return float2(0,0);
    float phase = impact.phase;
    // A ring can finish after rain stops only if its impact predates the stop.
    if (phase <= dryPhase) return float2(0,0);
    float gate = impact.gate;
    float active = smoothstep(gate, gate + max(0.015f, 0.15f * amount), amount);
    float radius = phase * 0.47f;
    // Skip cells outside compact support before sqrt. The outer support <= 0.55.
    if (active <= 0.0f || d2 >= (radius + width) * (radius + width)) return float2(0,0);
    float dist = sqrt(max(d2, 1e-10f));
    float band = (dist - radius) / width;
    float window = saturate(1.0f - abs(band));
    if (window <= 0.0f) return float2(0,0);
    float2 toCenter = -delta * invScale;
    float3 center = world + float3(toCenter.x, dot(heightSlope, toCenter), toCenter.y);
    active *= WaterRainExposureAt(center);
    // Compact polynomial ripple: zero value AND slope at both band limits.
    float wave = band * window * window * 6.75f;
    float life = smoothstep(0.0f, 0.08f, phase) * (1.0f - smoothstep(0.60f, 1.0f, phase));
    return delta * rsqrt(max(d2, 1e-10f)) * wave * life * active;
}

float2 WaterRainLayer(float3 world, float2 heightSlope, float footprint, float scale,
                          float2 offset, float clock, uint layerCycles, float amount, float dryAge, uint epoch)
{
    float2 p = world.xz * scale + offset;
    // An excluded nominal centre is at least a cell away on one axis.
    // Jitter <= .38 leaves .62, outside the maximum radial support of .55.
    int2 c = int2(floor(p - 0.5f));
    float lodFade = 1.0f - smoothstep(0.035f, 0.20f, footprint * scale);
    if (lodFade <= 0.001f) return float2(0,0);
    float frequency = float(layerCycles) * 0.01f;
    float time = clock * frequency;
    uint epochBase = epoch * layerCycles;
    float dryPhase = dryAge * frequency;
    float2 sum = WaterRainCell(p, c, time, epochBase, layerCycles, amount, dryPhase, world, heightSlope, rcp(scale))
               + WaterRainCell(p, c + int2(1,0), time, epochBase, layerCycles, amount, dryPhase, world, heightSlope, rcp(scale))
               + WaterRainCell(p, c + int2(0,1), time, epochBase, layerCycles, amount, dryPhase, world, heightSlope, rcp(scale))
               + WaterRainCell(p, c + int2(1,1), time, epochBase, layerCycles, amount, dryPhase, world, heightSlope, rcp(scale));
    return sum * lodFade;
}

float2 WaterRainField(float3 world, float2 heightSlope, float dist, float footprint, float amount, float4 weather, float dryAge, uint epoch)
{
#if WATER_RAIN_MODE == 0
    return float2(0,0);
#else
    float fade = 1.0f - smoothstep(WATER_RAIN_NEAR, WATER_RAIN_FAR, dist);
    if (dryAge >= 0.0f) amount = saturate(WATER_RAIN_AMOUNT * weather.x);
    [branch] if (water_rain_depth_params.w <= 0 || fade <= 0.001f || amount <= 0.001f) return float2(0,0);
    float t = weather.w;
    float2 r = WaterRainLayer(world, heightSlope, footprint, 2.6f, float2(0,0), t, 115u, amount, dryAge, epoch);
    r += 0.85f * WaterRainLayer(world, heightSlope, footprint, 4.1f, float2(13.7f,13.7f), t, 136u, amount, dryAge, epoch);
#if WATER_RAIN_THIRD_LAYER
    r += 0.65f * WaterRainLayer(world, heightSlope, footprint, 5.8f, float2(-27.3f,-27.3f), t, 152u, amount, dryAge, epoch);
#endif
    // Density selects how often water is hit. Even an isolated drop has momentum.
    return r * (WATER_RAIN_STRENGTH * fade * lerp(.65f,1.f,amount));
#endif
}


#endif
