#ifndef NATIVE_SOFT_WATER_HLSLI
#define NATIVE_SOFT_WATER_HLSLI

// Set to 0 to restore the original color and distortion passes.
#ifndef WATER_ENABLE_SOFT_SHORE
#define WATER_ENABLE_SOFT_SHORE 1
#endif

#ifndef WATER_ENABLE_TURBIDITY
#define WATER_ENABLE_TURBIDITY 1
#endif

#if WATER_ENABLE_SOFT_SHORE || (WATER_ENABLE_TURBIDITY && !defined(NATIVE_WATER_DISTORT))
Texture2D<float> water_opaque_depth : register(t14);
Texture2D<float4> water_opaque_position : register(t15);

static const float WaterShoreWidth = 0.35f; // metres normal to the surface
static const float WaterD24Step = 1.0f / 16777215.0f;

struct WaterShore
{
    float coverage;
    float depthMetres;
    float2 size;
    bool hasBed;
};

WaterShore WaterShoreAt(float4 raster)
{
    WaterShore shore;
    shore.coverage = 1.0f;
    shore.depthMetres = 0.0f;
    shore.hasBed = false;
    uint width, height;
    water_opaque_depth.GetDimensions(width, height);
    shore.size = float2(width, height);

    // Recover the rasterized, wave-displaced triangle in eye space. Both
    // programs use native/world.vs, including its legacy sample-center shift.
    float2 ndc = (raster.xy / max(shore.size, 1.0f) * 2.0f - 1.0f) * float2(1, -1);
    float2 rayXY = (ndc - native_raster.xy - float2(m_P._13, m_P._23)) / float2(m_P._11, m_P._22);
    float3 surface = float3(rayXY, 1.0f) * raster.w;
    float3 normal = cross(ddx(surface), ddy(surface));
    float normalSq = dot(normal, normal);

    // Integer SV_Position selects the same opaque sample for both passes.
    // D3D11 returns zero for an out-of-bounds Load or an unbound SRV.
    int3 pixel = int3(raster.xy, 0);
    float raw = water_opaque_depth.Load(pixel);
    float bedZ = water_opaque_position.Load(pixel).z;
    if (!(raw > 0.020001f && raw < 1.0f && bedZ > 0.0f &&
          m_P._34 < 0.0f && raster.w > 0.0f && normalSq > 1e-20f))
        return shore;

    shore.hasBed = true;
    // Project the ray segment onto the geometric normal. For d=A+B/z,
    // (dBed-dWater)*bedZ/(-B) is the segment length relative to surface.
    // This avoids subtracting two nearly equal FP16 eye-space positions.
    float eyeToPlane = abs(dot(surface, normal)) * rsqrt(normalSq);
    float metresPerDepth = eyeToPlane * bedZ / -m_P._34;
    float thickness = max(0.0f, raw - raster.z) * metresPerDepth;
    shore.depthMetres = thickness;
    float coverage = smoothstep(0.0f, WaterShoreWidth, thickness);
    // At range a single D24 step can span a significant part of the shore.
    float uncertain = smoothstep(0.1f, 0.5f, WaterD24Step * metresPerDepth / WaterShoreWidth);
    shore.coverage = lerp(coverage, 1.0f, uncertain);
    return shore;
}

#ifdef NATIVE_WATER_DISTORT
bool WaterRefractionBlocked(float4 raster, float2 depthSlope, WaterShore shore, float4 distortion)
{
    if (!shore.hasBed) return false;
    // Match the water contribution to the final combine, including the
    // material's SRC_ALPHA blend. Evaluate the water plane at the target.
    float2 delta = (distortion.xy - 0.5f) * (def_distort * distortion.a) * shore.size;
    int2 pixel = int2(floor(raster.xy + delta));
    if (all(pixel == int2(raster.xy))) return false;
    if (any(pixel < 0) || any(pixel >= int2(shore.size))) return true;
    float target = water_opaque_depth.Load(int3(pixel, 0));
    float projectedWater = raster.z + dot(float2(pixel) + 0.5f - raster.xy, depthSlope);
    return target <= 0.020001f || target + WaterD24Step < projectedWater;
}
#endif
#endif
#endif
