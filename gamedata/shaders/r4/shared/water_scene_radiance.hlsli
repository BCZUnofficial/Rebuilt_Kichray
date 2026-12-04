#ifndef R4_WATER_SCENE_RADIANCE_HLSLI
#define R4_WATER_SCENE_RADIANCE_HLSLI
float WaterSceneFog(float metres, float4 parameters)
{
    return saturate(metres * parameters.w + parameters.x);
}

// The installed scene-combine shoulder, before exposure and the old bloom.
half3 WaterScenePeakLimit(half3 color)
{
    return half3(color / (1.0h + max(0.0h, color - 1.2h) * 0.25h));
}
#endif
