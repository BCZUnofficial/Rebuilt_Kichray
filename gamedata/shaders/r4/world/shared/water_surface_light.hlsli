#ifndef WATER_SURFACE_LIGHT_HLSLI
#define WATER_SURFACE_LIGHT_HLSLI
#include "native/soft_water.hlsli"

#include "shared/water_weather.hlsli"

float3 WaterSkyDirection(float3 worldRay)
{
    // Invert the weather dome yaw. Its four vertical sides map the horizon
    // to cube y=-1, whereas on the top face vertex direction equals position.
    float2 local = float2(dot(worldRay.xz, float2(water_sky_rotation.x, -water_sky_rotation.y)),
                          dot(worldRay.xz, water_sky_rotation.yx));
    float y = max(worldRay.y, 0.0f);
    float side = max(abs(local.x), abs(local.y));
    return float3(local.x, y + min(0.0f, y - side), local.y);
}

bool WaterTorchBlocked(float3 waterPosition)
{
#if WATER_ENABLE_SOFT_SHORE || WATER_ENABLE_TURBIDITY
    uint width, height;
    water_opaque_depth.GetDimensions(width, height);
    float4 start = mul(m_VP, float4(water_torch_position_range.xyz, 1));
    float4 end = mul(m_VP, float4(waterPosition, 1));
    // The headlamp origin is offset from the eye. Check its short screen-space
    // parallax against opaque geometry along the beam, excluding the HUD range.
    [unroll] for (int i = 1; i <= 4; ++i)
    {
        float4 clip = lerp(start, end, i * 0.22f);
        if (clip.w <= 0.05f) continue;
        float3 ndc = clip.xyz / clip.w;
        float2 uv = (ndc.xy + native_raster.xy) * float2(0.5f, -0.5f) + 0.5f;
        if (any(uv < 0.0f) || any(uv >= 1.0f)) continue;
        float raw = water_opaque_depth.Load(int3(uv * float2(width,height), 0));
        float bias = 2.0f * WaterD24Step + 0.045f * abs(m_P._34) / (clip.w * clip.w);
        if (raw > 0.020001f && raw + bias < ndc.z) return true;
    }
#endif
    return false;
}

float WaterCrestGlint(float3 normal, float3 view, float3 light, float roughness,
                      float variance, float footprint)
{
    float normalView = saturate(dot(normal, view));
    float normalLight = saturate(dot(normal, light));
    if (normalView <= 1e-4f || normalLight <= 1e-4f) return 0.0f;
    float3 travel = float3(WaterWaveDirection0.x, 0, WaterWaveDirection0.y);
    float3 tangent = travel - normal * dot(normal, travel);
    float tangentLength2 = dot(tangent,tangent);
    float3 along = tangent * rsqrt(max(tangentLength2, 1e-6f));
    float3 across = cross(normal, along);
    float3 halfVector = WaterSafeNormal(light + view, normal);
    float slopeAlong = dot(halfVector, along), slopeAcross = dot(halfVector, across);
    float normalHalf = saturate(dot(normal, halfVector));
    float roughness2 = roughness * roughness;
    float alpha2 = clamp(roughness2 * roughness2 + WATER_SPEC_AA * variance, 0.0001f, 1.0f);
    // Preserve the distribution area while lengthening it in the swell direction.
    // Once separate crests are unresolved the lobe tends back to isotropic.
    float aspect = lerp(WATER_GLINT_CREST_ASPECT, 1.0f, smoothstep(0.12f, 0.65f, footprint));
    float aspect2 = aspect * aspect;
    float d = 1.0f + normalHalf * normalHalf * (alpha2 - 1.0f)
            + slopeAlong*slopeAlong * (rcp(aspect2) - 1.0f)
            + slopeAcross*slopeAcross * (aspect2 - 1.0f);
    float distribution = alpha2 / max(WATER_PI * d * d, 1e-8f);
    float viewMask = normalLight * sqrt(normalView*normalView*(1.0f-alpha2) + alpha2);
    float lightMask = normalView * sqrt(normalLight*normalLight*(1.0f-alpha2) + alpha2);
    float glint = distribution * WaterFresnel(dot(view, halfVector)) * normalLight
                * (0.5f * WATER_GLINT_GAIN / max(viewMask + lightMask, 1e-4f));
    return glint / (1.0f + glint / WATER_GLINT_PEAK);
}

float3 WaterTorchReflection(float3 worldPosition, float3 normal, float3 viewDirection,
                            float3 geometricNormal, float roughness, float variance, float3 material)
{
    [branch] if (water_torch_position_range.w <= 0.0f) return 0;
    float3 delta = water_torch_position_range.xyz - worldPosition;
    float distanceSq = dot(delta, delta);
    float range01 = distanceSq * water_torch_position_range.w * water_torch_position_range.w;
    [branch] if (range01 >= 1.0f || distanceSq < 1e-6f) return 0;
    float3 light = delta * rsqrt(distanceSq);
    float outer = water_torch_direction_cos.w;
    float cone = smoothstep(outer, lerp(outer, 1.0f, 0.58f), dot(-light, water_torch_direction_cos.xyz));
    [branch] if (cone <= 0.0f || dot(geometricNormal, light) <= 0.0f) return 0;
    if (WaterTorchBlocked(worldPosition)) return 0;
    // Steer the visible hot core with the water facets, inside the actual lit footprint.
    float3 tilt = normal - geometricNormal * dot(normal, geometricNormal);
    // The reflected ray turns by twice the facet tilt. This remains significant
    // for a vertical beam where Lambert's cosine changes only quadratically.
    float bend = min(1.9f, 4.0f * sqrt(saturate(1.0f - outer * outer)));
    float3 apparentRay = WaterSafeNormal(-light + bend * tilt, -light);
    float core = saturate((dot(apparentRay, water_torch_direction_cos.xyz) - outer) /
                          max(1.0f - outer, 1e-4f));
    // A narrower reflected core redistributes the broad spill onto facing facets.
    float attenuation = cone * lerp(0.23f, 1.87f, core * core * core) *
        (1.0f-range01) * (1.0f-range01) / (1.0f + 0.10f*distanceSq);
    float spec = WaterDirectionalGlint(normal, viewDirection, light, max(roughness, 0.31f), variance);
    float3 scattered = material * (0.54f * saturate(dot(normal,light)));
    return max(water_torch_color.rgb, 0.0f) * attenuation * (spec + scattered);
}
#endif
