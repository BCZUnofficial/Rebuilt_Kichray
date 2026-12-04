#ifndef R4_WATER_DIRECT_VISIBILITY
#define R4_WATER_DIRECT_VISIBILITY
#ifdef NATIVE_WATER_CAUSTIC_LIGHTING
Texture2D<float> water_direct_depth : register(t9);
SamplerComparisonState water_direct_compare : register(s9);
cbuffer WaterDirectProjection : register(b4)
#else
Texture2D<float> water_direct_depth : register(t12);
SamplerComparisonState water_direct_compare : register(s12);
cbuffer WaterDirectProjection : register(b3)
#endif
{
    row_major float4x4 water_world_to_shadow;
    float4 water_direct_map; // width, reserved
};

float WaterDirectVisibility(float3 world)
{
    float4 projected=mul(water_world_to_shadow,float4(world,1));
    if(projected.w<=0 || water_direct_map.x<=0) return 0;
    float3 uvz=projected.xyz/projected.w;
    float2 at=uvz.xy*water_direct_map.x-0.5;
    if(any(at<0) || any(at>=water_direct_map.x-1) || uvz.z<=0 || uvz.z>=1) return 0;
    return water_direct_depth.SampleCmpLevelZero(water_direct_compare,uvz.xy,uvz.z);
}
#endif
