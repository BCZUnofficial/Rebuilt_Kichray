#ifndef KICH_WATER20_SURFACE_H
#define KICH_WATER20_SURFACE_H

#define W20_PI 3.14159265358979323846f

float3 KichWaterSafeNormal(float3 v, float3 fallback)
{
    float l2 = dot(v, v);
    return l2 > 1e-10f ? v * rsqrt(max(l2, 1e-10f)) : fallback;
}

float2 KichWaterSafeDirection2(float2 v)
{
    return v * rsqrt(max(dot(v,v), 1e-10f));
}

#if W20_ENABLE_MACRO
float2 KichWaterMacroUV(float2 base)
{
    return base * W20_TILE_MACRO + W20_FLOW_DIRECTION * (timers.x * W20_FLOW_MACRO)
           + float2(0.317f, 0.793f);
}
#endif

// Rotate texture coordinates, then rotate sampled slopes back into base tangent space.
float2 KichWaterRotateUV(float2 p)
{
    const float c = 0.819152044f;
    const float s = 0.573576436f;
    return float2(c*p.x - s*p.y, s*p.x + c*p.y) * W20_FINE_SCALE;
}

float2 KichWaterUnrotate(float2 v)
{
    const float c = 0.819152044f;
    const float s = 0.573576436f;
    return float2(c*v.x + s*v.y, -s*v.x + c*v.y);
}

float KichWaterDetailFade(float dist)
{
    return 1.0f - smoothstep(W20_DETAIL_NEAR, W20_DETAIL_FAR, dist);
}

float2 KichWaterNormalSlope(float3 texel)
{
    float3 n = texel * 2.0f - 1.0f;
    return n.xy / max(n.z, 0.40f);
}

#ifndef KICH_WATER20_NO_WORLD_RAIN
// Integer hash: stable for negative world cells, no trigonometric hashing.
uint KichWaterHash(uint x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float KichWaterRainAmount()
{
#if W20_RAIN_MODE == 0
    return 0.0f;
#elif W20_RAIN_MODE == 2
    return saturate(W20_RAIN_AMOUNT);
#else
    // Compatibility heuristic, NOT actual rain intensity.
    float sun = dot(L_sun_color.rgb, float3(0.3f, 0.59f, 0.11f));
    float hemi = max(dot(L_hemi_color.rgb, float3(0.3f, 0.59f, 0.11f)), 1e-3f);
    float overcast = saturate(1.0f - sun / (hemi * 1.4f));
    return saturate(W20_RAIN_AMOUNT * smoothstep(0.12f, 0.90f, overcast));
#endif
}

float2 KichWaterRainCell(float2 p, int2 cell, float time, float amount)
{
    uint h = KichWaterHash(asuint(cell.x) * 0x9e3779b9u ^ asuint(cell.y) * 0x85ebca6bu);
    float2 rnd = float2(h & 65535u, h >> 16) * (1.0f / 65536.0f);
    float seed = float(KichWaterHash(h ^ 0x27d4eb2du) & 65535u) * (1.0f / 65536.0f);
    float phase = frac(time + seed);
    float gate = float(KichWaterHash(h ^ 0x165667b1u) & 65535u) * (1.0f / 65536.0f);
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

float2 KichWaterRainLayer(float2 worldXZ, float footprint, float scale,
                          float2 offset, float time, float amount)
{
    float2 p = worldXZ * scale + offset;
    // Four nearest nominal centers cover all possible rings: jitter <= .15,
    // max support .55, excluded centers >= .85 on at least one axis.
    int2 c = int2(floor(p - 0.5f));
    float lodFade = 1.0f - smoothstep(0.035f, 0.20f, footprint * scale);
    if (lodFade <= 0.001f) return float2(0,0);
    float2 sum = KichWaterRainCell(p, c, time, amount)
               + KichWaterRainCell(p, c + int2(1,0), time, amount)
               + KichWaterRainCell(p, c + int2(0,1), time, amount)
               + KichWaterRainCell(p, c + int2(1,1), time, amount);
    return sum * lodFade;
}

float2 KichWaterRainSlope(float2 worldXZ, float dist, float footprint, float amount)
{
#if W20_RAIN_MODE == 0
    return float2(0,0);
#else
    float fade = 1.0f - smoothstep(W20_RAIN_NEAR, W20_RAIN_FAR, dist);
    if (fade <= 0.001f || amount <= 0.001f) return float2(0,0);
    float2 r = KichWaterRainLayer(worldXZ, footprint, 2.6f, float2(0,0), timers.x * 1.15f, amount);
    r += 0.85f * KichWaterRainLayer(worldXZ, footprint, 4.1f, float2(13.7f,13.7f), timers.x * 1.36f, amount);
#if W20_RAIN_THIRD_LAYER
    r += 0.65f * KichWaterRainLayer(worldXZ, footprint, 5.8f, float2(-27.3f,-27.3f), timers.x * 1.52f, amount);
#endif
    return r * (W20_RAIN_STRENGTH * fade * amount);
#endif
}

#endif // KICH_WATER20_NO_WORLD_RAIN

float KichWaterFresnel(float cosine)
{
    float g = 1.0f - saturate(cosine);
    float g2 = g*g;
    return W20_F0 + (1.0f - W20_F0) * g2*g2*g;
}

float KichWaterSunSpec(float3 n, float3 v, float3 l, float roughness,
                       float variance, float occlusion)
{
    float nv = saturate(dot(n,v));
    float nl = saturate(dot(n,l));
    if (nv <= 1e-4f || nl <= 1e-4f || occlusion <= 0.0f) return 0.0f;
    float3 h = KichWaterSafeNormal(l+v,n);
    float nh = saturate(dot(n,h));
    float vh = saturate(dot(v,h));
    float a = roughness * roughness;
    // Filter GGX squared alpha using screen-space normal variation.
    float a2 = clamp(a*a + W20_SPEC_AA * variance, 1e-4f, 1.0f);
    float d = nh*nh*(a2 - 1.0f) + 1.0f;
    float D = a2 / max(W20_PI*d*d, 1e-8f);
    float gv = nl * sqrt(nv*nv*(1.0f-a2) + a2);
    float gl = nv * sqrt(nl*nl*(1.0f-a2) + a2);
    float vis = 0.5f / max(gv + gl, 1e-4f);
    float spec = D * vis * KichWaterFresnel(vh) * nl * occlusion * W20_SUN_SPEC_GAIN;
    return spec / (1.0f + spec / max(W20_SUN_SPEC_LIMIT, 1e-3f));
}

#endif
