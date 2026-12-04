#ifndef R4_WATER_FINE_FIELD
#define R4_WATER_FINE_FIELD
#include "r4/shared/level_water_geometry.hlsli"
#include "r4/shared/water_detail_uv.hlsli"
#include "r4/shared/water_rain_field.hlsli"

float3 WaterPackedAxis(uint c)
{
    float3 v=float3((c>>16)&255u,(c>>8)&255u,c&255u)*(2.f/255.f)-1.f;
    return v*rsqrt(max(dot(v,v),1e-8f));
}

float2 WaterFineField(LevelWaterTriangle tri,float3 world,float footprint,float viewDistance,
                      float sceneTime,float4 weather,float4 phase,uint rainEpoch,
                      Texture2D<float4> normalMap,SamplerState normalSampler)
{
    float2 worldXZ=world.xz;
    float2 slope=0;
    float uvFootprint=footprint*tri.detail*(W20_TILE_FINE*WATER_FINE_SCALE);
    float dryWeight=1-smoothstep(.025f,.16f,uvFootprint);
    uint w,h;normalMap.GetDimensions(w,h);
    [branch] if(tri.detail>0 && dryWeight>0 && w>0 && h>0){
        float3 bary=LevelWaterWeights(tri,worldXZ);
        // The native VS animates each authored vertex before rasterization.
        // Interpolate those UVs here too, including the phase on long triangles.
        float2 uv=WaterFineSourceUV(tri.uv[0],tri.a.xz,sceneTime,sceneTime*.1f)*bary.x
                 +WaterFineSourceUV(tri.uv[1],tri.b.xz,sceneTime,sceneTime*.1f)*bary.y
                 +WaterFineSourceUV(tri.uv[2],tri.c.xz,sceneTime,sceneTime*.1f)*bary.z;
        float lod=log2(max(1.f,uvFootprint*max(w,h)));
        float3 encoded=normalMap.SampleLevel(normalSampler,WaterRotateUV(uv),lod).xyz;
        float2 local=WaterUnrotate(WaterNormalSlope(encoded));
        float2 t=WaterPackedAxis(tri.basis[0].x).xz*bary.x+WaterPackedAxis(tri.basis[1].x).xz*bary.y
                +WaterPackedAxis(tri.basis[2].x).xz*bary.z;
        float2 b=WaterPackedAxis(tri.basis[0].y).xz*bary.x+WaterPackedAxis(tri.basis[1].y).xz*bary.y
                +WaterPackedAxis(tri.basis[2].y).xz*bary.z;
        slope=(t*local.x+b*local.y)*dryWeight;
    }
    float rain=saturate(WATER_RAIN_AMOUNT * weather.x);
    float2 heightSlope=WaterRainHeightSlope(cross(tri.b-tri.a,tri.c-tri.a));
    world.y=tri.a.y+dot(worldXZ-tri.a.xz,heightSlope); // Exact height also when refraction crosses an adjacent face.
    return slope+WaterRainField(world,heightSlope,viewDistance,footprint,rain,weather,phase.w,rainEpoch)*WATER_RAIN_GAIN;
}
#endif
