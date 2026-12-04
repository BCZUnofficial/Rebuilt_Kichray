#include "common.h"
#include "shared\kich_water20_config.h"
#include "shared\kich_water20_move.h"

struct v_vert
{
    float4 P     : POSITION;
    float4 N     : NORMAL;
    float4 T     : TANGENT;
    float4 B     : BINORMAL;
    float4 color : COLOR0;
    float2 uv    : TEXCOORD0;
};

struct vf
{
    float4 hpos    : SV_Position;
    float2 tbase   : TEXCOORD0;
    float2 tnorm0  : TEXCOORD1;
    float2 tnorm1  : TEXCOORD2;
    half3  M1      : TEXCOORD3;
    half3  M2      : TEXCOORD4;
    half3  M3      : TEXCOORD5;
    half3  v2point : TEXCOORD6;
    half4  c0      : COLOR0;
    float  fog     : FOG;
};

vf main_vs_2_0 (v_vert v)
{
    vf o;
    float4 P = KichWaterMove(v.P);
    o.v2point = P.xyz - eye_position.xyz;
    o.tbase = unpack_tc_base(v.uv, v.T.w, v.B.w);
    o.tnorm0 = KichWaterMidUV(o.tbase, P.xz);
    o.tnorm1 = KichWaterFineUV(o.tbase, P.xz);

    float3 N = unpack_bx2(v.N);
    float3 T = unpack_bx2(v.T);
    float3 B = unpack_bx2(v.B);
    KichWaterDeformBasis(v.P.xyz, N, T, B);
    N *= rsqrt(max(dot(N,N),1e-10f));
    T *= rsqrt(max(dot(T,T),1e-10f));
    B *= rsqrt(max(dot(B,B),1e-10f));
    float3x3 xform = mul((float3x3)m_W, float3x3(
        T.x,B.x,N.x, T.y,B.y,N.y, T.z,B.z,N.z));
    o.M1 = xform._11_12_13;
    o.M2 = xform._21_22_23;
    o.M3 = xform._31_32_33;

    // Preserve the original baked color/hemi/sun-occlusion contract.
    float3 L_rgb = v.color.xyz;
    float3 L_hemi = v_hemi(N) * v.N.w;
    float3 L_sun = L_sun_color.rgb * saturate(dot(N,-L_sun_dir_w.xyz)) * v.color.w;
    float3 L_final = max(L_rgb + L_hemi + L_sun + L_ambient.rgb, 0.0f);
    o.hpos = mul(m_VP, P);
    o.fog = calc_fogging(P);
    // The forward pass needs baked hemisphere exposure for the sky reflection.
    // Directional visibility is sampled at the water surface in the pixel shader.
    o.c0 = float4(L_final, v.N.w);
    return o;
}
