#ifndef R4_WATER_SSR_HLSLI
#define R4_WATER_SSR_HLSLI
#include "r4/shared/water_scene_radiance.hlsli"

// RGB is the lit opaque scene before exposure. A is positive view-space Z
// in metres, zero for HUD and sky.
#ifndef WATER_SSR_DECODE
#define WATER_SSR_DECODE(rgb) (rgb)
#endif

float4 WaterScreenSample(float2 uv, float2 size)
{
    int2 cell = clamp(int2(uv * size), int2(0, 0), int2(size) - 1);
    return WATER_SSR_SCENE.Load(int3(cell, 0));
}

bool WaterNarrowForeground(float2 uv, float2 size, float z)
{
    // A finite bar may span many march samples lengthwise. Look across it
    // in the image to distinguish its silhouette from a solid wall. These
    // samples only classify the occluder; their colours are never reflected.
    float2 radius = clamp(size.y * 0.045, 6.0, 58.0) / size;
    float farSide = z + max(0.35, z * 0.035);
    bool bounded = false;
    [unroll] for (int axis = 0; axis < 2; ++axis)
    {
        float2 duv = axis == 0 ? float2(0.0, radius.y) : float2(radius.x, 0.0);
        if (any(uv - duv < 0.0) || any(uv + duv >= 1.0)) continue;
        float a = WaterScreenSample(uv - duv, size).a;
        float b = WaterScreenSample(uv + duv, size).a;
        bounded = bounded || ((a == 0.0 || a > farSide) && (b == 0.0 || b > farSide));
    }
    return bounded;
}

float3 WaterScreenRadiance(float2 hit, float2 size, float4 nearest, float tolerance)
{
    // Only mix neighbouring colours that belong to the hit surface.
    float2 position = hit * size - 0.5;
    int2 corner = (int2)floor(position);
    float2 f = frac(position);
    float3 sum = 0.0;
    float total = 0.0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        int2 offset = int2(k & 1, k >> 1);
        float2 w = lerp(1.0 - f, f, (float2)offset);
        int2 coord = clamp(corner + offset, int2(0, 0), int2(size) - 1);
        float4 tap = WATER_SSR_SCENE.Load(int3(coord, 0));
        float stamp = w.x * w.y * saturate(1.0 - abs(tap.a - nearest.a) / tolerance);
        sum += tap.rgb * stamp;
        total += stamp;
    }
    return sum / max(total, 1e-5);
}

float3 WaterScreenReflection(float3 originEye, float3 rayEye, float2 projectionScale,
                             float2 projectionCenterUV, float3 fallback)
{
    float3 start = originEye + rayEye * clamp(originEye.z * 0.00045, 0.008, 0.03);
    float reach = 94.0;
    if (rayEye.z < -0.001)
        reach = min(reach, (start.z - 0.18) / -rayEye.z);
    if (start.z <= 0.18 || reach <= 0.02) return fallback;

    uint width, height;
    WATER_SSR_SCENE.GetDimensions(width, height);
    float2 size = float2(width, height);
    float3 end = start + rayEye * reach;
    float2 uv0 = start.xy / start.z * projectionScale + projectionCenterUV;
    float2 delta = end.xy / end.z * projectionScale + projectionCenterUV - uv0;
    float2 signDirection = lerp(-1.0, 1.0, step(0.0, delta));
    float2 limit = (step(0.0, delta) - uv0) / (signDirection * max(abs(delta), 1e-7));
    float span = saturate(min(limit.x, limit.y));
    float lengthPixels = length(delta * size);
    float pixels = lengthPixels * span;
    if (min(width, height) < 2 || any(uv0 < 0.0) || any(uv0 >= 1.0) || pixels < 0.75)
        return fallback;

    float invStart = rcp(start.z), invEnd = rcp(end.z);
    float previous = 0.0;
    float receiverDepth = WaterScreenSample(uv0, size).a;
    bool front = receiverDepth <= 0.0 || receiverDepth > start.z + max(0.002, 0.0005 * start.z);
    int steps = (int)clamp(ceil(pixels / 4.0), 4.0, 32.0);
    // A crossing close to the water can happen on the first step; use the
    // receiver depth above to bracket it. Finer initial spacing preserves
    // contact hits while keeping samples on the distant reflected bank.
    const float linearPart = 0.22;
    // Do not spend another full march behind neighbouring leaves or bars.
    int silhouettes = 0;
    float coverEnd = -1.0;
    float coverDepth = 0.0;
    [loop] for (int i = 1; i <= steps; ++i)
    {
        float u = (float)i / steps;
        float t = span * u * lerp(linearPart, 1.0, u);
        if (t <= previous) continue;
        float z = rcp(lerp(invStart, invEnd, t));
        float bed = WaterScreenSample(uv0 + delta * t, size).a;
        if (bed <= 0.0 || z < bed)
        {
            front = true;
            previous = t;
            coverEnd = -1.0;
            continue;
        }

        float hi = t;
        if (coverEnd >= 0.0)
        {
            if (t > coverEnd) break;
            // Still behind the near camera silhouette. A far surface that
            // emerges at matching depth is visible in its own screen pixel.
            if (bed <= coverDepth || z - bed > 0.04 + 0.004 * z)
            {
                previous = t;
                continue;
            }
            front = true;
            previous = t;
            coverEnd = -1.0;
        }
        if (front)
        {
            float lo = previous;
            [unroll] for (int j = 0; j < 5; ++j)
            {
                float mid = (lo + hi) * 0.5;
                float test = WaterScreenSample(uv0 + mid * delta, size).a;
                float zr = rcp(lerp(invStart, invEnd, mid));
                if (test > 0.0 && zr >= test) hi = mid; else lo = mid;
            }
            float2 hit = uv0 + delta * hi;
            float hitZ = rcp(lerp(invStart, invEnd, hi));
            float4 nearest = WaterScreenSample(hit, size);
            float tolerance = 0.12 + 0.012 * hitZ;
            float penetration = hitZ - nearest.a;
            [branch] if (nearest.a > 0.0 && penetration < tolerance)
            {
                float2 margin = min(hit, 1.0 - hit) * size;
                float rim = smoothstep(0.35, clamp(height * 0.007, 1.5, 8.0), min(margin.x, margin.y));
                float dist = reach * hi * hitZ * invEnd;
                float weight = (1.0 - smoothstep(tolerance * 0.30, tolerance, penetration)) * rim
                             * smoothstep(0.008, 0.05, dist) * (1.0 - smoothstep(73.0, 94.0, dist));
                if (weight <= 0.0) return fallback;
                float3 radiance = WaterScreenRadiance(hit, size, nearest, tolerance);
                float eyeDistance = length(originEye);
                float fogSurface = WaterSceneFog(eyeDistance, fog_params);
                float fogHit = WaterSceneFog(eyeDistance + dist, fog_params);
                float extraFog = saturate((fogHit - fogSurface) / max(1.0 - fogSurface, 1e-5));
                radiance = lerp(radiance, fog_color.rgb, extraFog);
                return lerp(fallback, WATER_SSR_DECODE(radiance), weight);
            }
        }
        else hi = previous;

        // A discontinuous silhouette can put camera-facing geometry well
        // in FRONT of the reflected ray. Resume only if we can see free
        // space again within a narrow projected strip. A continuous wall
        // consumes the strip and ends the trace.
        if (++silhouettes > 3) break;
        float maxStrip = clamp(height * 0.012, 3.0, 16.0) / lengthPixels;
        bool clear = false;
        [unroll] for (int k = 1; k <= 3; ++k)
        {
            float ahead = min(span, hi + maxStrip * (float)(k * k) / 9.0);
            float test = WaterScreenSample(uv0 + delta * ahead, size).a;
            float zr = rcp(lerp(invStart, invEnd, ahead));
            if (!clear && (test <= 0.0 || test > zr))
            {
                previous = ahead;
                clear = true;
            }
        }
        if (!clear)
        {
            float2 edge = uv0 + delta * hi;
            float nearZ = WaterScreenSample(edge, size).a;
            float rayZ = rcp(lerp(invStart, invEnd, hi));
            if (nearZ <= 0.0 || rayZ - nearZ < max(0.35, nearZ * 0.035) ||
                !WaterNarrowForeground(edge, size, nearZ)) break;
            coverDepth = nearZ + max(0.4, nearZ * 0.06);
            coverEnd = hi + min(size.y * 0.24, 260.0) / lengthPixels;
            previous = hi;
            front = false;
            continue;
        }
        front = true;
    }
    return fallback;
}
#endif
