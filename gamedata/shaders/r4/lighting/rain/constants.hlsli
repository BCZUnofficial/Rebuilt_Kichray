#ifndef NATIVE_RAIN_CONSTANTS
#define NATIVE_RAIN_CONSTANTS
cbuffer RainConstants : register(b0)
{
    row_major float4x4 eye_to_world;
    row_major float4x4 eye_to_rain;
    row_major float4x4 world_to_eye;
    float4 weather; // wetness, visible rain intensity, seconds, positive depth bias
    float4 limits; // fade start/end, HUD raw depth limit, rain-map UV guard
    float4 dimensions; // scene width/height, receiver XZ offset (metres), accumulated puddle water
    float4 wind; // xy: world XZ wind velocity in metres/second; zw reserved
    float4 projection; // inverse projection XY, projection Z scale/offset; zero disables reconstruction
    float2 water_origin;
    float water_inverse_cell;
    float water_pad;
    uint2 water_cells;
    uint2 water_pad2;
};
Texture2D<float4> scene_position : register(t0);
Texture2D<float4> scene_normal : register(t1);
Texture2D<float4> scene_albedo : register(t2);
Texture2D<float> scene_depth : register(t3);
Texture2D<float> rain_depth : register(t4);
Texture2D<float4> patched_layer : register(t5);
Texture2D<float4> splash_atlas : register(t6);
Texture2D<float4> flowing_normal : register(t7);
// X24_TYPELESS_G8_UINT exposes stencil in the unsigned green channel.
Texture2D<uint2> scene_stencil : register(t8);
Texture2D<float> object_wetness : register(t9); // 0 static; 1 + retained object film
#include "r4/shared/level_water_geometry.hlsli"
StructuredBuffer<uint> water_lookup : register(t10);
StructuredBuffer<LevelWaterTriangle> water_triangles : register(t11);
SamplerComparisonState rain_compare : register(s0);
SamplerState splash_linear : register(s1);
SamplerState flow_wrap : register(s2);
#endif
