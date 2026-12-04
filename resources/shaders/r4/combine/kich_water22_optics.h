#ifndef KICH_WATER22_OPTICS_H
#define KICH_WATER22_OPTICS_H
#include "kich_water22_config.h"

#if defined(USE_DISTORT) && W22_ENABLE_DEPTH_TAG
struct KichWater22Depth
{
    float tagged;
    float valid;
    float waterZ;
    float path;
};

float KichWater22Path(float3 scenePos, float waterZ)
{
    // s_position is the view-space position. Both Z values must use the
    // same positive view-space convention. Convert axial Z to ray length.
    float rayScale = length(scenePos) / max(scenePos.z, 1e-4f);
    return min(max(scenePos.z - waterZ, 0.0f)*rayScale, W22_MAX_OPTICAL_PATH);
}

KichWater22Depth KichWater22ReadDepth(float b, float3 scenePos)
{
    KichWater22Depth d;
    d.tagged = 0.0f; d.valid = 0.0f; d.waterZ = 0.0f; d.path = 0.0f;
    // Nonnegative legacy blur values are not water tags. UNORM clamps
    // negative writes to zero, leaving the legacy path in place.
    if (!(b < -0.001f)) return d;
    d.tagged = 1.0f;
    float a = saturate(W22_TAG_BLEND_WEIGHT);
    float sourceTag = -(b - W22_TAG_CLEAR_B*(1.0f-a))/max(a,1e-4f);
    if (!(sourceTag >= W22_TAG_BIAS-0.002f &&
          sourceTag <= W22_TAG_BIAS+W22_TAG_SPAN+0.002f)) return d;
    float u = saturate((sourceTag-W22_TAG_BIAS)/W22_TAG_SPAN);
    d.waterZ = exp2(u*W22_TAG_LOG_RANGE)-1.0f;
    if (!(d.waterZ > 0.0f && d.waterZ <= W22_MAX_WATER_Z &&
          scenePos.z > 1e-4f && scenePos.z >= d.waterZ-W22_DEPTH_TOLERANCE)) return d;
    d.valid = 1.0f;
    d.path = KichWater22Path(scenePos,d.waterZ);
    return d;
}

float2 KichWater22Refraction(float2 uv, float2 shift, inout KichWater22Depth d)
{
    float shore = smoothstep(W22_SHORE_START,W22_SHORE_END,d.path);
    float2 candidate = uv + shift*shore;
    if (any(candidate < 0.0f) || any(candidate > 1.0f)) return uv;
    float3 p = tex2D(s_position,candidate).xyz;
    // Do not pull foreground objects or invalid/sky positions into the water.
    if (!(p.z > 1e-4f && p.z >= d.waterZ-W22_DEPTH_TOLERANCE)) return uv;
    // Require that the displaced pixel is also in the tagged water region.
    // This rejects samples across a shoreline or an occluding object.
    float b = tex2D(s_distort,candidate).z;
    KichWater22Depth neighbor = KichWater22ReadDepth(b,p);
    if (neighbor.valid < 0.5f ||
        abs(neighbor.waterZ-d.waterZ) > max(0.30f,d.waterZ*0.06f)) return uv;
    d.path = lerp(d.path,neighbor.path,shore*0.65f);
    return candidate;
}

float KichWater22Focus(float2 uv, float2 shift, float b)
{
#if W22_ENABLE_CAUSTICS
    // Derivatives must be evaluated outside the per-pixel water branch.
    float2 ux = ddx(uv), uy = ddy(uv);
    float2 dx = ux + ddx(shift), dy = uy + ddy(shift);
    float baseDet = abs(ux.x*uy.y-ux.y*uy.x);
    float det = abs(dx.x*dy.y-dx.y*dy.x);
    float focusing = saturate((1.0f-det/max(baseDet,1e-12f))*1.5f);
    float edge = max(abs(ddx(b)),abs(ddy(b)));
    return focusing*(1.0f-smoothstep(0.015f,0.07f,edge));
#else
    return 0.0f;
#endif
}

float3 KichWater22Apply(float3 color, KichWater22Depth d, float focus)
{
    float3 result = color;
    if (d.valid > 0.5f)
    {
        float opticalPath = max(d.path-W22_SHORE_START,0.0f);
        float3 T = exp(-W22_ABSORPTION*opticalPath);
        float lum = dot(max(color,0.0f),float3(0.2126f,0.7152f,0.0722f));
        float3 scatter = lum*W22_SCATTER_TINT*W22_SCATTER_GAIN;
        result = lerp(color,color*T+scatter*(1.0f-T),saturate(W22_OPTICAL_BLEND));
#if W22_ENABLE_CAUSTICS
        float window = smoothstep(0.07f,0.25f,d.path)
                     *(1.0f-smoothstep(1.0f,3.0f,d.path));
        // Multiplicative, modest and suppressed in dark pixels.
        float lightMask = smoothstep(0.12f,0.55f,lum);
        result *= 1.0f + W22_CAUSTIC_GAIN*focus*window*lightMask;
#endif
    }
#if W22_DEBUG == 1
    if (d.tagged > 0.5f)
        result = lerp(result,d.valid > 0.5f ? float3(0.0f,0.75f,0.8f)
                                             : float3(0.8f,0.25f,0.0f),0.70f);
#elif W22_DEBUG == 2
    if (d.valid > 0.5f)
    {
        float g = saturate(d.path/3.0f);
        result = lerp(result,float3(g,g,g),0.80f);
    }
#endif
    return result;
}
#endif
#endif
