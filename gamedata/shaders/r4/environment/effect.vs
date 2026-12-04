#include "common.hlsli"
#ifdef R4_RAIN_SPLASH
#include "rain_particle_visibility.hlsli"
#endif
EffectOut EffectVS(EffectIn v) {
    EffectOut o;
    o.p=mul(float4(v.p,1),wvp);
    o.eye_z=o.p.w;
    o.c=v.c.bgra; o.uv=v.uv;
#ifdef R4_RAIN_SPLASH
    if(RainParticleCovered(v.contact,true))o.p=float4(0,0,-1,1);
#endif
#ifdef R4_PLAIN_RAIN_STREAK
    o.world=v.p;
#endif
    return o;
}
