#include "rain_light.hlsli"

RainStreakOut RainStreakVS(EffectIn v)
{
    RainStreakOut o;
    o.p = mul(float4(v.p, 1.0), wvp);
    o.color = v.c.bgra;
    // Плавное затухание капель ближе 1.25 м, чтобы не мельтешили прямо перед камерой
    float dist = length(v.p - rain_eye.xyz);
    o.color.a *= smoothstep(0.30, 1.25, dist);
    o.uv = v.uv;
    o.world = v.p;
    return o;
}
