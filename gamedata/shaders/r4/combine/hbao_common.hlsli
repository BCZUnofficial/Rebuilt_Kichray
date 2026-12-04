cbuffer HbaoConstants : register(b0)
{
    float4 ao_raster; // full width, height, inverse projection X and Y
    float4 ao_params; // projection Z scale/offset, radius in metres, intensity
};
Texture2D<float> ao_depth : register(t0);
Texture2D<float4> ao_normal : register(t1);

bool WorldDepth(float raw)
{
    // Both horizon passes read the world depth before the first-person model is drawn.
    return raw >= 0.0 && raw < 1.0;
}

float EyeZ(float raw)
{
    return ao_params.y / (raw - ao_params.x);
}

float2 PixelToEyeScale()
{
    // World geometry adds the SoC half-texel raster offset. Pixel (x,y),
    // rather than (x+.5,y+.5), is the source projection's sample location.
    return float2(2.0, -2.0) * ao_raster.zw / ao_raster.xy;
}

float2 OctFold(float2 v)
{
    return (1.0 - abs(v.yx)) * float2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

float2 PackGuideNormal(float3 n)
{
    float2 uv = n.xy / max(dot(abs(n), 1.0), 1e-5);
    return n.z >= 0.0 ? uv : OctFold(uv);
}

float3 UnpackGuideNormal(float2 uv)
{
    float3 n = float3(uv, 1.0 - abs(uv.x) - abs(uv.y));
    if (n.z < 0.0) n.xy = OctFold(n.xy);
    return normalize(n);
}
