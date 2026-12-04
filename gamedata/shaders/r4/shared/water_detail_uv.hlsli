#ifndef R4_WATER_DETAIL_UV
#define R4_WATER_DETAIL_UV
#include "r4/shared/water_detail_config.hlsli"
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


float2 WaterFineSourceUV(float2 base,float2 p,float time,float slowTime)
{
    float2 k=float2(.2111f,.2333f)*W20_UV_AMP_FINE;
    float angle=slowTime*W20_UV_SPEED_FINE+dot(p,k);
    float s,c; sincos(angle,s,c);
    return base*W20_TILE_FINE+W20_UV_AMP_FINE*float2(s,c)+W20_FLOW_DIRECTION*(time*W20_FLOW_FINE);
}
#endif
