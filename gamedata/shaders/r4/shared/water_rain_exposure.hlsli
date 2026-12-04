#ifndef R4_WATER_RAIN_EXPOSURE
#define R4_WATER_RAIN_EXPOSURE
#ifdef NATIVE_WATER_CAUSTIC_LIGHTING
Texture2D<float> water_rain_depth : register(t18);
#else
Texture2D<float> water_rain_depth : register(t10);
#endif
SamplerComparisonState water_rain_compare : register(s10);
cbuffer WaterRainProjection : register(b6)
{
    float4 water_rain_world_to_uv; // World XZ scale and offset in the top-down atlas.
    float4 water_rain_depth_params; // Y scale, biased depth offset, half texel, valid.
};

float3 WaterRainProjectionAt(float3 world)
{
    return float3(world.xz * water_rain_world_to_uv.xy + water_rain_world_to_uv.zw,
                  world.y * water_rain_depth_params.x + water_rain_depth_params.y);
}

bool WaterRainCoversProjection(float3 p)
{
    float edge=water_rain_depth_params.z;
    return water_rain_depth_params.w>0 && all(p.xy>=edge) && all(p.xy<=1-edge)
        && p.z>=0 && p.z<=1;
}

bool WaterRainMapCovers(float3 world)
{
    return WaterRainCoversProjection(WaterRainProjectionAt(world));
}

float WaterRainExposureAt(float3 world)
{
    float3 p=WaterRainProjectionAt(world);
    if(!WaterRainCoversProjection(p)) return 0;
    return water_rain_depth.SampleCmpLevelZero(water_rain_compare,p.xy,p.z);
}
#endif
