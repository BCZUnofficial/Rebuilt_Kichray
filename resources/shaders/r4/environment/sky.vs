#include "common.hlsli"
SkyOut SkyVS(SkyIn v) {
    SkyOut o;
    o.p=mul(float4(v.p,1),wvp);
    o.dome_position=v.p;
    o.uv0=v.uv0; o.uv1=v.uv1;
    float4 c=v.c.bgra;
    float scale=tonemap.SampleLevel(tonemap_surface,float2(.5,.5),.5).x;
    o.c=float4(c.rgb*scale*2.0,c.a);
    return o;
}
