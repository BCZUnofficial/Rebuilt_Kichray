#include "common.hlsli"
CloudsOut CloudsVS(CloudsIn v) {
    CloudsOut o;
    o.p=mul(float4(v.p,1),wvp);
    float4 dir=v.dir.bgra;
    float2 d0=dir.xy*2-1;
    float2 d1=dir.wz*2-1;
    o.uv0=v.p.xz*.7+d0*timers.z*(2*.05);
    o.uv1=v.p.xz*2.8+d1*timers.z*(2*.025);
    o.c=v.c.bgra;
    o.c.a*=pow(v.p.y,25);
    o.c.rgb*=tonemap.SampleLevel(tonemap_surface,float2(.5,.5),.5).x;
    return o;
}
