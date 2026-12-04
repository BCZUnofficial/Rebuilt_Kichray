#include "common.hlsli"

CloudsOut CloudsVS(CloudsIn v)
{
    CloudsOut o;
    o.p = mul(float4(v.p, 1), wvp);
    float4 dir = v.dir.bgra;
    float2 d0 = dir.xy * 2.0 - 1.0;
    float2 d1 = dir.wz * 2.0 - 1.0;
    o.uv0 = v.p.xz * 0.7 + d0 * timers.z * (2.0 * 0.05);
    o.uv1 = v.p.xz * 2.8 + d1 * timers.z * (2.0 * 0.025);
    o.c = v.c.bgra;

    // Плавное растворение облаков у горизонта вместо обрезки половины неба через pow(v.p.y, 25)
    o.c.a *= smoothstep(0.04, 0.36, saturate(v.p.y));
    o.c.rgb *= tonemap.SampleLevel(tonemap_surface, float2(0.5, 0.5), 0.5).x;
    return o;
}
