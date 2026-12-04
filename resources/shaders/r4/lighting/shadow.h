#ifndef SHADOW_H
#define SHADOW_H

#include "common.h"

#define KERNEL 1.0f

//////////////////////////////////////////////////////////////////////////////////////////
// software (оставлено для совместимости)
//////////////////////////////////////////////////////////////////////////////////////////
half sample_sw (float2 tc, float2 shift, float depth_cmp)
{
    static const float ts = KERNEL / float(SMAP_size);
    tc += shift * ts;

    float texsize = SMAP_size;
    float offset  = 0.5f / texsize;
    float2 Tex00  = tc + float2(-offset, -offset);
    float2 Tex01  = tc + float2(-offset,  offset);
    float2 Tex10  = tc + float2( offset, -offset);
    float2 Tex11  = tc + float2( offset,  offset);
    float4 depth  = float4(
        depth_cmp - tex2D(s_smap, Tex00).x,
        depth_cmp - tex2D(s_smap, Tex01).x,
        depth_cmp - tex2D(s_smap, Tex10).x,
        depth_cmp - tex2D(s_smap, Tex11).x);
    half4 compare = step(depth, 0);
    float2 fr     = frac(Tex00 * texsize);
    half2 ifr     = half2(1, 1) - fr;
    half4 fr4     = half4(ifr.x * ifr.y, ifr.x * fr.y, fr.x * ifr.y, fr.x * fr.y);
    return dot(compare, fr4);
}

half shadow_sw (float4 tc)
{
    float2 tc_dw = tc.xy / tc.w;
    half4 s;
    s.x = sample_sw(tc_dw, float2(-1, -1), tc.z);
    s.y = sample_sw(tc_dw, float2(+1, -1), tc.z);
    s.z = sample_sw(tc_dw, float2(-1, +1), tc.z);
    s.w = sample_sw(tc_dw, float2(+1, +1), tc.z);
    return dot(s, 1.h / 4.h);
}

//////////////////////////////////////////////////////////////////////////////////////////
// hardware + Rotated Poisson PCF (DX11 ComparisonState)
//////////////////////////////////////////////////////////////////////////////////////////
half sample_hw_pcf (float4 tc, float4 shift)
{
    static const float ts = KERNEL / float(SMAP_size);
    return tex2Dproj(s_smap, tc + tc.w * shift * ts).x;
}

float2x2 ShadowRotation(float2 pos)
{
    float angle = 6.2831853f * frac(52.9829189f * frac(dot(pos, float2(0.06711056f, 0.00583715f))));
    float s, c;
    sincos(angle, s, c);
    return float2x2(c, -s, s, c);
}

// 12-точечный диск Пуассона с поворотом IGN для точечных источников и прожекторов
half shadow_hw_poisson (float4 tc, float radius_scale)
{
    float2 uv_proj = (tc.xy / max(tc.w, 1e-6f)) * float(SMAP_size);
    float2x2 rot = ShadowRotation(uv_proj);
    float ts = radius_scale / float(SMAP_size);

    half sum = 0.0h;
    [unroll] for (int i = 0; i < 12; ++i)
    {
        float r = sqrt((float(i) + 0.5f) / 12.0f);
        float theta = float(i) * 2.39996323f;
        float ds, dc;
        sincos(theta, ds, dc);
        float2 disk_offset = mul(float2(dc, ds) * r, rot) * ts;
        sum += tex2Dproj(s_smap, float4(tc.xy + tc.w * disk_offset, tc.zw)).x;
    }
    return sum * (1.0h / 12.0h);
}

// Двухкольцевой контактно-адаптивный PCF для солнца (Contact-Hardening Penumbra):
// Внутреннее ядро (4 точки) сохраняет чёткий контакт у ног и стен,
// внешнее кольцо (12 точек) формирует широкую мягкую полутень от высоких крон и крыш.
half shadow_sun_adaptive (float4 tc, float4 tcJ)
{
    float2 uv_proj = (tc.xy / max(tc.w, 1e-6f)) * float(SMAP_size);
    float2x2 rot = ShadowRotation(uv_proj);
    float inv_smap = 1.0f / float(SMAP_size);

    // 1. Внутреннее компактное ядро (радиус 0.85 текселя) — отвечает за жёсткий контакт
    half inner_sum = 0.0h;
    [unroll] for (int i = 0; i < 4; ++i)
    {
        float theta = float(i) * 1.5707963f + 0.392699f;
        float ds, dc;
        sincos(theta, ds, dc);
        float2 offset = mul(float2(dc, ds) * (0.85f * inv_smap), rot);
        inner_sum += tex2Dproj(s_smap, float4(tc.xy + tc.w * offset, tc.zw)).x;
    }
    half inner = inner_sum * 0.25h;

    // 2. Внешнее широкое кольцо полутени (радиус 1.2 .. 3.4 текселя)
    half outer_sum = 0.0h;
    [unroll] for (int j = 0; j < 12; ++j)
    {
        float r = lerp(0.35f, 1.0f, sqrt((float(j) + 0.5f) / 12.0f));
        float theta = float(j) * 2.39996323f;
        float ds, dc;
        sincos(theta, ds, dc);
        float2 offset = mul(float2(dc, ds) * (r * 3.4f * inv_smap), rot);
        outer_sum += tex2Dproj(s_smap, float4(tc.xy + tc.w * offset, tc.zw)).x;
    }
    half outer = outer_sum * (1.0h / 12.0h);

    // Если внутреннее ядро полностью в тени (inner < 0.05) или полностью на свету (inner > 0.95),
    // сохраняем чёткий силуэт; на полутени плавно смешиваем с широким кольцом
    half edge_factor = 1.0h - abs(inner * 2.0h - 1.0h);
    return lerp(inner, outer, 0.35h + 0.55h * edge_factor);
}

half shadow_hw (float4 tc)
{
    return shadow_hw_poisson(tc, 1.25f);
}

//////////////////////////////////////////////////////////////////////////////////////////
// hardware (ATI) + DF24/Fetch4 (оставлено для совместимости)
//////////////////////////////////////////////////////////////////////////////////////////
half sample_hw_f4 (float4 tc, float4 shift)
{
    static const float ts = KERNEL / float(SMAP_size);
    float4 T4             = tc / tc.w;
           T4.xy         += shift.xy * ts;

    float4 D4             = tex2D(s_smap, T4);
    float4 compare        = T4.z < D4;

    float texsize         = SMAP_size;
    float2 fr             = frac(T4.xy * texsize);
    half2 ifr             = half2(1, 1) - fr;
    half4 fr4             = half4(ifr.x * ifr.y, ifr.x * fr.y, fr.x * ifr.y, fr.x * fr.y);
    half4 fr4s            = fr4.zywx;

    return dot(compare, fr4s);
}

half shadow_hw_f4 (float4 tc)
{
    half s0 = sample_hw_f4(tc, float4(-1, -1, 0, 0));
    half s1 = sample_hw_f4(tc, float4(+1, -1, 0, 0));
    half s2 = sample_hw_f4(tc, float4(-1, +1, 0, 0));
    half s3 = sample_hw_f4(tc, float4(+1, +1, 0, 0));
    return (s0 + s1 + s2 + s3) / 4.h;
}

//////////////////////////////////////////////////////////////////////////////////////////
// select hardware or software shadowmaps
//////////////////////////////////////////////////////////////////////////////////////////
#ifdef USE_HWSMAP_PCF
    half shadow (float4 tc) { return shadow_hw(tc); }
#else
    #ifdef USE_FETCH4
        half shadow (float4 tc) { return shadow_hw_f4(tc); }
    #else
        half shadow (float4 tc) { return shadow_sw(tc); }
    #endif
#endif

//////////////////////////////////////////////////////////////////////////////////////////
// testbed (ближние солнечные тени accum_sun_near)
//////////////////////////////////////////////////////////////////////////////////////////
half4 test (float4 tc, half2 offset)
{
    float4 tcx = float4(tc.xy + tc.w * offset, tc.zw);
    return tex2Dproj(s_smap, tcx);
}

half shadowtest (float4 tc, float4 tcJ)
{
#ifdef USE_HWSMAP_PCF
    return shadow_hw_poisson(tc, 2.2f);
#else
    half4 r;
    const float scale = (2.7f / float(SMAP_size));
    half4 J0 = tex2Dproj(jitter0, tcJ) * scale;
    half4 J1 = tex2Dproj(jitter1, tcJ) * scale;

    r.x = test(tc, J0.xy).x;
    r.y = test(tc, J0.wz).y;
    r.z = test(tc, J1.xy).z;
    r.w = test(tc, J1.wz).x;
    return dot(r, 1.h / 4.h);
#endif
}

half shadowtest_sun (float4 tc, float4 tcJ)
{
#ifdef USE_HWSMAP_PCF
    // Двухкольцевой контактно-адаптивный PCF (16 аппаратных PCF-выборок = 64 текселя)
    return shadow_sun_adaptive(tc, tcJ);
#else
    half4 r;
    const float scale = (2.0f / float(SMAP_size));
    half4 J0 = tex2D(jitter0, tcJ) * scale;
    half4 J1 = tex2D(jitter1, tcJ) * scale;

    r.x = test(tc, J0.xy).x;
    r.y = test(tc, J0.wz).y;
    r.z = test(tc, J1.xy).z;
    r.w = test(tc, J1.wz).x;
    return dot(r, 1.h / 4.h);
#endif
}

//////////////////////////////////////////////////////////////////////////////////////////
#ifdef USE_SUNMASK
half sunmask (float4 P)
{
    float2 tc = mul(m_sunmask, P);
    return tex2D(s_lmap, tc).w;
}
#else
half sunmask (float4 P) { return 1.h; }
#endif

#endif
