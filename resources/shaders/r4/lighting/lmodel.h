#ifndef LMODEL_H
#define LMODEL_H

#include "common.h"

#ifdef NATIVE_WET_SURFACE
float NativeWetSurfaceLobe(float3 source_point, float3 source_normal, float3 to_light)
{
    float3 lengths2 = float3(dot(source_point, source_point),
        dot(source_normal, source_normal), dot(to_light, to_light));
    if (!all(isfinite(lengths2)) || any(lengths2 <= 1e-12)) return 0.0;
    float3 V = -source_point * rsqrt(lengths2.x);
    float3 N = source_normal * rsqrt(lengths2.y);
    float3 L = to_light * rsqrt(lengths2.z);
    float nl = saturate(dot(N, L)), nv = saturate(dot(N, V));
    if (!(nl > 0.0) || !(nv > 0.0)) return 0.0;
    float3 half_vector = L + V;
    float half_length2 = dot(half_vector, half_vector);
    if (!(half_length2 > 1e-12) || !isfinite(half_length2)) return 0.0;
    float3 H = half_vector * rsqrt(half_length2);
    float nh = saturate(dot(N, H)), vh = saturate(dot(V, H));
    const float a2 = 0.0256;
    float denominator = 1.0 + (a2 - 1.0) * nh * nh;
    float peak = a2 / denominator;
    peak = saturate(peak * peak);
    float grazing = 1.0 - vh;
    float grazing2 = grazing * grazing;
    float fresnel = 0.02 + 0.98 * grazing2 * grazing2 * grazing;
    float masking_l = nl / (0.92 * nl + 0.08);
    float masking_v = nv / (0.92 * nv + 0.08);
    return 1.5 * peak * min(4.0, 64.0 * fresnel) * masking_l * masking_v;
}

half4 NativeWetSurfaceLight(half4 source, float3 source_point, float3 normal, float3 to_light)
{
    if (native_wet_surface_params.x == 0.0) return source;
    float coat = native_wet_surface.Load(int3(native_wet_surface_pixel, 0));
    if (!(coat > 0.0)) return source;
    source.w += saturate(coat) * NativeWetSurfaceLobe(source_point, normal, to_light);
    return source;
}
#endif

// Гладкий микро-фасетный спекуляр (GGX) вместо ступенчатой выборки из квантованной 3D-текстуры s_material
half SmoothMaterialSpecular(half3 N, half3 V, half3 L, half3 H, half m, half lut_spec)
{
    half nl = saturate(dot(N, L));
    half nv = saturate(dot(N, V));
    half nh = saturate(dot(N, H));
    half vh = saturate(dot(V, H));
    if (nl <= 0.0h || nv <= 0.0h) return 0.0h;

    // Шероховатость зависит от индекса материала m в X-Ray (металл гладкий, бетон/земля шероховатые)
    half rough = lerp(0.42h, 0.22h, saturate(m * 1.35h));
    half a2 = rough * rough;
    a2 *= a2;

    half denom = 1.0h + (a2 - 1.0h) * nh * nh;
    half ndf = a2 / max(3.14159h * denom * denom, 1e-4h);

    half grazing = 1.0h - vh;
    half g2 = grazing * grazing;
    half fresnel = 0.04h + 0.96h * (g2 * g2 * grazing);

    half ggx_spec = ndf * fresnel * nl * 0.45h;
    // Смешиваем гладкий GGX с исходным вкладом материала, чтобы сохранить баланс яркости сцены
    return lerp(lut_spec, ggx_spec, 0.65h);
}

//////////////////////////////////////////////////////////////////////////////////////////
// Lighting formulas
half4 plight_infinity (half m, half3 point, half3 normal, half3 light_direction)
{
    half3 N = normal;
    half3 V = -normalize(point);
    half3 L = -light_direction;
    half3 H = normalize(L + V);
    half4 light = tex3D(s_material, half3(dot(L, N), dot(H, N), m));
    light.w = SmoothMaterialSpecular(N, V, L, H, m, light.w);
#ifdef NATIVE_WET_SURFACE
    light = NativeWetSurfaceLight(light, point, normal, L);
#endif
    return light;
}

half4 plight_infinity2 (half m, half3 point, half3 normal, half3 light_direction)
{
    half3 N = normal;
    half3 V = -normalize(point);
    half3 L = -light_direction;
    half3 H = normalize(L + V);
    half3 R = reflect(-V, N);
    half  s = saturate(dot(H, N));
    half  f = saturate(dot(-V, R));
    s *= f;
    half4 r = tex3D(s_material, half3(dot(L, N), s, m));
    r.w = pow(saturate(s), 4);
    return r;
}

half4 plight_local (half m, half3 point, half3 normal, half3 light_position, half light_range_rsq, out float rsqr)
{
    half3 N   = normal;
    half3 L2P = point - light_position;
    half3 V   = -normalize(point);
    half3 L   = -normalize((half3)L2P);
    half3 H   = normalize(L + V);
    rsqr = dot(L2P, L2P);

    // Плавное затухание к нулю на границе радиуса источника (убирает резкое кольцо от фонарика и ламп)
    half att_linear = saturate(1.0h - rsqr * light_range_rsq);
    half att = att_linear * att_linear;

    half4 light = tex3D(s_material, half3(dot(L, N), dot(H, N), m));
    light.w = SmoothMaterialSpecular(N, V, L, H, m, light.w);
#ifdef NATIVE_WET_SURFACE
    light = NativeWetSurfaceLight(light, point, normal, L);
#endif
    return att * light;
}

half4 blendp (half4 value, float4 tcp)
{
    #ifndef FP16_BLEND
        value += (half4)tex2Dproj(s_accumulator, tcp);
    #endif
    return value;
}

half4 blend (half4 value, float2 tc)
{
    #ifndef FP16_BLEND
        value += (half4)tex2D(s_accumulator, tc);
    #endif
    return value;
}

#endif
