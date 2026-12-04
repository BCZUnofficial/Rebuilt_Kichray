// Simplified static world pass for a low-resolution mirrored view. Source textures
// follow the same UNORM sampling convention as the R4 deferred material pass.
cbuffer CaptureFrame : register(b0)
{
    row_major float4x4 worldToClip;
    float4 sunDirectionPlane;
    float4 sunColor;
    float4 hemisphere;
    float4 ambient;
};
Texture2D<float4> baseTexture : register(t0);
SamplerState baseSampler : register(s0);

struct Input
{
    float3 position : POSITION;
    float4 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 worldX : INSTANCE0;
    float4 worldY : INSTANCE1;
    float4 worldZ : INSTANCE2;
    // UV scale, alpha reference, packed normal flag, hemisphere scale
    float4 material : INSTANCE3;
    float hemiBias : INSTANCE4;
};
struct Varyings
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float3 light : TEXCOORD1;
    float depth : TEXCOORD2;
    nointerpolation float alphaRef : TEXCOORD3;
    float clipWater : SV_ClipDistance0;
};
Varyings captureVS(Input i)
{
    float4 p = float4(i.position,1);
    float3 world = float3(dot(p,i.worldX),dot(p,i.worldY),dot(p,i.worldZ));
    float3 n = i.material.z > 0 ? i.normal.bgr * 2 - 1 : i.normal.xyz;
    float3 normal = normalize(float3(dot(n,i.worldX.xyz),dot(n,i.worldY.xyz),dot(n,i.worldZ.xyz)));
    float hemi = saturate(i.normal.a * i.material.w + i.hemiBias);
    Varyings o;
    o.position = mul(float4(world,1),worldToClip);
    o.depth = o.position.w;
    o.clipWater = world.y - sunDirectionPlane.w + .015;
    o.uv = i.uv * i.material.x;
    o.alphaRef = i.material.y;
    o.light = ambient.rgb + hemisphere.rgb * hemi + sunColor.rgb * saturate(dot(normal,-sunDirectionPlane.xyz));
    return o;
}
float4 capturePS(Varyings i) : SV_Target
{
    float4 albedo = baseTexture.Sample(baseSampler,i.uv);
    clip(albedo.a - i.alphaRef);
    return float4(albedo.rgb * i.light,i.depth);
}
