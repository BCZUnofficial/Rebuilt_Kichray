#include "hbao_full_common.hlsli"

Texture2D<float> world_depth : register(t0);
RWTexture2DArray<float> slice_depth : register(u0);

[numthreads(8,8,1)]
void main(uint3 lane : SV_DispatchThreadID)
{
    if (any(lane.xy >= (uint2(ao_raster.xy) + 3u) / 4u)) return;
    uint2 pixel = FullPixel(lane);
    slice_depth[lane] = all(pixel < uint2(ao_raster.xy)) ? world_depth.Load(int3(pixel,0)) : 1.0;
}
