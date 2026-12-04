#ifndef NATIVE_SUN_SHAFTS_CONSTANTS
#define NATIVE_SUN_SHAFTS_CONSTANTS
cbuffer SunShaftsConstants:register(b0)
{
    row_major float4x4 shadow_matrix;
    float4 sun_color_intensity;
    float4 ray; // near and far view Z, inverse projection X/Y
    float4 dimensions; // scene width/height, volume width/height
    float4 limits; // shadow UV guard, HUD raw depth limit, padding
};
Texture2D<float4> scene_position:register(t0);
Texture2D<float> scene_depth:register(t1);
Texture2D<float> solar_depth:register(t2);
Texture2D<float2> shafts:register(t3); // FP32 illuminated mass and total air mass
Texture2D<float> tonemap:register(t4);
Texture2D<float4> jitter0:register(t5);
SamplerComparisonState shadow_compare:register(s0);
SamplerState shadow_point:register(s1);
SamplerState jitter_point_wrap:register(s2);

bool IsSky(float raw_depth) { return raw_depth>=1.0; }
bool IsHud(float raw_depth) { return raw_depth<=limits.y; }
int2 ClampFull(int2 p) { return clamp(p,int2(0,0),int2(dimensions.xy)-1); }
#endif
