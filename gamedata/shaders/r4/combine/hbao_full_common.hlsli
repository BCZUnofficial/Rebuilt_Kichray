cbuffer HbaoConstants : register(b0)
{
    float4 ao_raster; // Full width, height, reciprocal projection scales.
    float4 ao_params; // D3D depth scale, offset, world radius, intensity.
};

bool InsideRaster(int2 pixel)
{
    return all(pixel >= 0) && all(pixel < int2(ao_raster.xy));
}

uint DepthSlice(uint2 pixel)
{
    return (pixel.x & 3u) + ((pixel.y & 3u) << 2);
}

uint2 FullPixel(uint3 lane)
{
    return lane.xy * 4u + uint2(lane.z & 3u, lane.z >> 2);
}

float ViewDepth(float raw)
{
    return ao_params.y / (raw - ao_params.x);
}

float2 EyePixelScale()
{
    // SoC world projection already incorporates the half-texel raster offset.
    return float2(2.0, -2.0) * ao_raster.zw / ao_raster.xy;
}
