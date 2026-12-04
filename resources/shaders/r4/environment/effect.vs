#include "common.hlsli"
EffectOut EffectVS(EffectIn v) {
    EffectOut o;
    o.p=mul(float4(v.p,1),wvp);
    o.eye_z=o.p.w;
    o.c=v.c.bgra; o.uv=v.uv;
    return o;
}
