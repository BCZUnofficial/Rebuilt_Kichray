#include "rain_light.hlsli"

RainStreakOut RainStreakVS(EffectIn v)
{
    RainStreakOut o;
    o.p = mul(float4(v.p, 1.0), wvp);
    o.color = v.c.bgra;
    o.uv = v.uv;
    o.world = v.p;
    return o;
}
