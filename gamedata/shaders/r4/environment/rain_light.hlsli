#ifndef NATIVE_RAIN_LIGHT
#define NATIVE_RAIN_LIGHT
#include "common.hlsli"

float3 RainTorchLight(float3 position)
{
    float inv_range = rain_torch_position_range.w;
    if (inv_range <= 0.0) return 0.0;
    float3 from_light = position - rain_torch_position_range.xyz;
    float distance2 = dot(from_light, from_light);
    float cos_angle = dot(from_light, rain_torch_direction_cos.xyz) * rsqrt(max(1e-8, distance2));
    float outer = rain_torch_direction_cos.w;
    float beam = smoothstep(outer, lerp(outer, 1.0, 0.54), cos_angle);
    float distance_fade = saturate(1.0 - distance2 * inv_range * inv_range);
    return max(0.0, rain_torch_color.rgb) * (beam * distance_fade * distance_fade);
}

struct RainStreakOut
{
    float4 p : SV_Position;
    float4 color : COLOR0;
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
};
#endif
