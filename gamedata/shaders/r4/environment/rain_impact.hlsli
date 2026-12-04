#include "rain_light.hlsli"

Texture2D<float4> impact_layer : register(t4);
Texture2D<float4> impact_position : register(t5);
Texture2D<float4> impact_bed : register(t6);

struct ImpactPixel
{
    float4 p : SV_Position;
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 profile : TEXCOORD2;
    float opacity : TEXCOORD3;
    nointerpolation uint part : TEXCOORD4;
};

float WaterAmount(int2 pixel)
{
    float4 sample_value = impact_layer.Load(int3(pixel, 0));
    return sample_value.a < 0 ? saturate(length(sample_value.xyz) - 1.0) : 0.0;
}
