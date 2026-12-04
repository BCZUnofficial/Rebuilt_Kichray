#ifndef WATER_SURFACE_H
#define WATER_SURFACE_H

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

// Rotate texture coordinates, then rotate sampled slopes back into base tangent space.
float2 WaterRotateUV(float2 p)
{
    const float c = 0.819152044f;
    const float s = 0.573576436f;
    return float2(c*p.x - s*p.y, s*p.x + c*p.y) * WATER_FINE_SCALE;
}

float2 WaterUnrotate(float2 v)
{
    const float c = 0.819152044f;
    const float s = 0.573576436f;
    return float2(c*v.x + s*v.y, -s*v.x + c*v.y);
}

float2 WaterNormalSlope(float3 texel)
{
    float3 n = texel * 2.0f - 1.0f;
    return n.xy / max(n.z, 0.40f);
}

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
    float2 position = worldXZ * WATER_PATTERN_WORLD_SCALE;
    const float2 direction0 = WaterSafeDirection2(WATER_SWELL_DIRECTION0);
    const float2 direction1 = WaterSafeDirection2(WATER_SWELL_DIRECTION1);
    const float2 direction2 = WaterSafeDirection2(WATER_SWELL_DIRECTION2);
    float3 phase = float3(dot(position, direction0), dot(position, direction1),
                          dot(position, direction2)) * WATER_SWELL_FREQUENCY
                 - timers.x * WATER_SWELL_SPEED + WATER_SWELL_PHASE;
    float3 footprint = max(abs(ddx(phase)), abs(ddy(phase)));
    float3 fade = 1.0f - smoothstep(WATER_PATTERN_FADE_START,
                                  WATER_PATTERN_FADE_END, footprint);
    float3 slope = sin(phase) * WATER_SWELL_SLOPE * fade;
    return direction0 * slope.x + direction1 * slope.y + direction2 * slope.z;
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

#ifndef WATER_NO_RAIN_FUNCTIONS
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

float WaterRainAmount()
{
#if WATER_RAIN_MODE == 0
    return 0.0f;
#elif WATER_RAIN_MODE == 2
    return saturate(WATER_RAIN_AMOUNT);
#else
    // Compatibility heuristic, NOT actual rain intensity.
    float sun = dot(L_sun_color.rgb, float3(0.3f, 0.59f, 0.11f));
    float hemi = max(dot(L_hemi_color.rgb, float3(0.3f, 0.59f, 0.11f)), 1e-3f);
    float overcast = saturate(1.0f - sun / (hemi * 1.4f));
    return saturate(WATER_RAIN_AMOUNT * smoothstep(0.12f, 0.90f, overcast));
#endif
}

float2 WaterRainCell(float2 p, int2 cell, float time, float amount)
{
    uint h = WaterHash(asuint(cell.x) * 0x9e3779b9u ^ asuint(cell.y) * 0x85ebca6bu);
    float2 rnd = float2(h & 65535u, h >> 16) * (1.0f / 65536.0f);
    float seed = float(WaterHash(h ^ 0x27d4eb2du) & 65535u) * (1.0f / 65536.0f);
    float phase = frac(time + seed);
    float gate = float(WaterHash(h ^ 0x165667b1u) & 65535u) * (1.0f / 65536.0f);
    float active = smoothstep(gate, gate + 0.15f, amount);
    float2 center = float2(cell) + 0.5f + (rnd - 0.5f) * 0.30f;
    float2 delta = p - center;
    float d2 = dot(delta, delta);
    float radius = phase * 0.47f;
    const float width = 0.080f;
    // Skip cells outside compact support before sqrt. The outer support <= 0.55.
    if (active <= 0.0f || d2 >= (radius + width) * (radius + width)) return float2(0,0);
    float dist = sqrt(max(d2, 1e-10f));
    float band = (dist - radius) / width;
    float window = saturate(1.0f - abs(band));
    // Compact polynomial ripple: zero value AND slope at both band limits.
    float wave = band * window * window * 6.75f;
    float life = smoothstep(0.0f, 0.08f, phase) * (1.0f - smoothstep(0.60f, 1.0f, phase));
    return delta * rsqrt(max(d2, 1e-10f)) * wave * life * active;
}

float2 WaterRainLayer(float2 worldXZ, float footprint, float scale,
                          float2 offset, float time, float amount)
{
    float2 p = worldXZ * scale + offset;
    // Four nearest nominal centers cover all possible rings: jitter <= .15,
    // max support .55, excluded centers >= .85 on at least one axis.
    int2 c = int2(floor(p - 0.5f));
    float lodFade = 1.0f - smoothstep(0.035f, 0.20f, footprint * scale);
    if (lodFade <= 0.001f) return float2(0,0);
    float2 sum = WaterRainCell(p, c, time, amount)
               + WaterRainCell(p, c + int2(1,0), time, amount)
               + WaterRainCell(p, c + int2(0,1), time, amount)
               + WaterRainCell(p, c + int2(1,1), time, amount);
    return sum * lodFade;
}

float2 WaterRainSlope(float2 worldXZ, float dist, float footprint, float amount)
{
#if WATER_RAIN_MODE == 0
    return float2(0,0);
#else
    float fade = 1.0f - smoothstep(WATER_RAIN_NEAR, WATER_RAIN_FAR, dist);
    if (fade <= 0.001f || amount <= 0.001f) return float2(0,0);
    float2 r = WaterRainLayer(worldXZ, footprint, 2.6f, float2(0,0), timers.x * 1.15f, amount);
    r += 0.85f * WaterRainLayer(worldXZ, footprint, 4.1f, float2(13.7f,13.7f), timers.x * 1.36f, amount);
#if WATER_RAIN_THIRD_LAYER
    r += 0.65f * WaterRainLayer(worldXZ, footprint, 5.8f, float2(-27.3f,-27.3f), timers.x * 1.52f, amount);
#endif
    return r * (WATER_RAIN_STRENGTH * fade * amount);
#endif
}

#endif // WATER_NO_RAIN_FUNCTIONS

float WaterFresnel(float cosine)
{
    float g = 1.0f - saturate(cosine);
    float g2 = g*g;
    return WATER_F0 + (1.0f - WATER_F0) * g2*g2*g;
}

float WaterSunSpec(float3 n, float3 v, float3 l, float roughness,
                       float variance, float occlusion)
{
    float nv = saturate(dot(n,v));
    float nl = saturate(dot(n,l));
    if (nv <= 1e-4f || nl <= 1e-4f || occlusion <= 0.0f) return 0.0f;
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
    float spec = D * vis * WaterFresnel(vh) * nl * occlusion * WATER_SUN_SPEC_GAIN;
    return spec / (1.0f + spec / max(WATER_SUN_SPEC_LIMIT, 1e-3f));
}

#endif
