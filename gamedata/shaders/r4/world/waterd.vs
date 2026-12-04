#include "common.h"
#include "shared/water_surface_config.h"
#include "shared/water_motion.h"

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
    float4 hpos   : SV_Position;
    float2 tbase  : TEXCOORD0;
    float2 tdist0 : TEXCOORD1;
    float2 tdist1 : TEXCOORD2;
    float3 worldXZY : TEXCOORD3;
};

vf main (v_vert v)
{
    vf o;
    float4 P = WaterMove(v.P);
    o.tbase = unpack_tc_base(v.uv,v.T.w,v.B.w);
    o.tdist0 = WaterMidUV(o.tbase,P.xz);
    o.tdist1 = WaterFineUV(o.tbase,P.xz);
    o.worldXZY = P.xzy;
    o.hpos = mul(m_VP,P);
    return o;
}
