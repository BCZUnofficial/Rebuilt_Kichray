#ifndef WATER_SURFACE_H
#define WATER_SURFACE_H
#include "shared/water_weather.hlsli"
#include "r4/shared/water_wave_field.hlsli"

#define WATER_PI 3.14159265358979323846f

float3 WaterSafeNormal(float3 v, float3 fallback)
{
    float l2 = dot(v, v);
    return l2 > 1e-10f ? v * rsqrt(max(l2, 1e-10f)) : fallback;
}

float2 WaterSafeDirection2(float2 v)
{
    return v * rsqrt(max(dot(v,v), 1e-10f));
}

#if WATER_ENABLE_MACRO
float2 WaterMacroUV(float2 base)
{
    return base * WATER_TILE_MACRO
           + WaterSafeDirection2(WATER_FLOW_MACRO_DIRECTION) * (timers.x * WATER_FLOW_MACRO)
           + float2(0.317f, 0.793f);
}
#endif

#include "r4/shared/water_detail_uv.hlsli"

float WaterUVFootprint(float2 uv)
{
    return max(length(ddx(uv)), length(ddy(uv)));
}

float2 WaterDetailWeights(float2 midUV, float2 fineUV)
{
    float2 footprint = float2(WaterUVFootprint(midUV), WaterUVFootprint(fineUV));
    return 1.0f - smoothstep(
        float2(WATER_MID_FADE_START, WATER_FINE_FADE_START),
        float2(WATER_MID_FADE_END, WATER_FINE_FADE_END), footprint);
}

// Shared world coordinates keep phases continuous across material UV seams.
// The result is a world-XZ slope, applied after the material tangent basis.
float2 WaterSwellSlope(float2 worldXZ)
{
    float3 phase = WaterWavePhases(worldXZ, water_wave_phase.xyz);
    float3 footprint = max(abs(ddx(phase)), abs(ddy(phase)));
    float3 fade = 1.0f - smoothstep(WATER_PATTERN_FADE_START,
                                  WATER_PATTERN_FADE_END, footprint);
    return WaterWaveSlope(phase, WaterWaveAmplitudes(water_weather.yz) * fade);
}

float2 WaterRippleStrength(float2 worldXZ)
{
    float2 position = worldXZ * WATER_PATTERN_WORLD_SCALE;
    float bandPhase = dot(position, WaterSafeDirection2(WATER_BAND_DIRECTION))
                    * WATER_BAND_FREQUENCY - timers.x * WATER_BAND_SPEED;
    float bendPhase = dot(position, WaterSafeDirection2(WATER_BAND_BEND_DIRECTION))
                    * WATER_BAND_BEND_FREQUENCY + timers.x * WATER_BAND_BEND_SPEED + 1.7f;
    // Bound the warped phase footprint without taking derivatives of derivatives.
    float2 phase = float2(bandPhase, bendPhase);
    float2 footprint = max(abs(ddx(phase)), abs(ddy(phase)));
    float bandFootprint = footprint.x + abs(WATER_BAND_BEND) * footprint.y;
    float fade = 1.0f - smoothstep(WATER_PATTERN_FADE_START,
                                 WATER_PATTERN_FADE_END, bandFootprint);
    float variation = sin(bandPhase + WATER_BAND_BEND * sin(bendPhase)) * fade;
    // Unresolved bands return to their mean instead of forming distant stripes.
    return max(0.0f, 1.0f + WATER_BAND_STRENGTH * variation);
}

float2 WaterSwellOffset(float2 slope)
{
    // Map the continuous world-XZ pattern to the existing encoded RG scale.
    // This artistic offset is not a physical projection into screen refraction.
    return 0.5f * slope * rsqrt(1.0f + dot(slope, slope)) * WATER_SWELL_REFRACTION;
}

float3 WaterLegacyNormal(float3 mid, float3 fine, float2 weights, float2 strength)
{
    const float3 flat = float3(0, 0, 1);
    // All details must flatten before normalization, including the legacy pair.
    float3 midNormal = lerp(flat, mid * 2.0f - 1.0f, weights.x);
    float3 fineNormal = lerp(flat, fine * 2.0f - 1.0f, weights.y);
    // Scale XY only: a strong band must not extrapolate Z through the surface.
    midNormal.xy *= strength.x;
    fineNormal.xy *= strength.y;
    // With unit weights and strength, this is the old mid+fine-1 expression.
    return 0.5f * (midNormal + fineNormal);
}

float WaterViewWeight(float3 geometricNormal, float3 viewDirection)
{
    float grazing = 1.0f - saturate(abs(dot(geometricNormal, viewDirection)));
    float grazing2 = grazing * grazing;
    return grazing2 * grazing2;
}

float WaterSurfaceOpacity(float baseAlpha, float viewWeight)
{
    float body = saturate(WATER_OPACITY_NEAR + WATER_TEXTURE_OPACITY * saturate(baseAlpha));
    return lerp(body, saturate(WATER_OPACITY_GRAZING), viewWeight);
}

float WaterDetailRoughness(float roughness, float2 weights)
{
    float2 power = float2(WATER_NORMAL_MID * WATER_NORMAL_MID,
                          WATER_NORMAL_FINE * WATER_NORMAL_FINE);
    float lost = dot(power, 1.0f - weights * weights) / max(power.x + power.y, 1e-5f);
    return lerp(roughness, max(roughness, WATER_LOD_ROUGHNESS), saturate(lost));
}

#include "r4/shared/water_rain_field.hlsli"

float WaterRainAmount()
{
#if WATER_RAIN_MODE == 0
    return 0.0f;
#else
    // Smooth the roughness response after the last drop even though a live
    // ring keeps the density at which the water was struck.
    return saturate(WATER_RAIN_AMOUNT * (water_weather.x - 1.15f * max(0,water_wave_phase.w)));
#endif
}

float2 WaterRainSlope(float3 world,float2 heightSlope,float dist,float footprint,float amount)
{
    return WaterRainField(world,heightSlope,dist,footprint,amount,water_weather,water_wave_phase.w,uint(water_sky_rotation.z));
}

float WaterFresnel(float cosine)
{
    float g = 1.0f - saturate(cosine);
    float g2 = g*g;
    return WATER_F0 + (1.0f - WATER_F0) * g2*g2*g;
}

float WaterDirectionalGlint(float3 n, float3 v, float3 l, float roughness,
                            float variance)
{
    float nv = saturate(dot(n,v));
    float nl = saturate(dot(n,l));
    if (nv <= 1e-4f || nl <= 1e-4f) return 0.0f;
    float3 h = WaterSafeNormal(l+v,n);
    float nh = saturate(dot(n,h));
    float vh = saturate(dot(v,h));
    float a = roughness * roughness;
    // Filter GGX squared alpha using screen-space normal variation.
    float a2 = clamp(a*a + WATER_SPEC_AA * variance, 1e-4f, 1.0f);
    float d = nh*nh*(a2 - 1.0f) + 1.0f;
    float D = a2 / max(WATER_PI*d*d, 1e-8f);
    float gv = nl * sqrt(nv*nv*(1.0f-a2) + a2);
    float gl = nv * sqrt(nl*nl*(1.0f-a2) + a2);
    float vis = 0.5f / max(gv + gl, 1e-4f);
    float spec = D * vis * WaterFresnel(vh) * nl * WATER_GLINT_GAIN;
    // Bound peak facet radiance before applying cloud cover and baked shade so
    // the whole profile scales linearly with visibility and source colour.
    return spec / (1.0f + spec / WATER_GLINT_PEAK);
}

#endif
