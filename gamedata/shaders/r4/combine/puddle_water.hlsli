#ifndef R4_PUDDLE_WATER
#define R4_PUDDLE_WATER

#define WATER_SSR_SCENE s_image
#include "r4/shared/water_ssr.hlsli"
#undef WATER_SSR_SCENE

// Negative alpha identifies standing water. The packed normal length gives
// coverage, including the thinner and more transparent bank of the puddle.
Texture2D<float4> puddle_layer : register(t11);

float3 PuddleBottomTap(int2 texel, float3 position, float3 bottom)
{
    if (puddle_layer.Load(int3(texel, 0)).a >= 0.0)
        return bottom; // Includes out-of-viewport loads (zero in D3D11).
    float3 delta = s_position.Load(int3(texel, 0)).xyz - position;
    // Reject objects in front of the water and disconnected ground behind it.
    float height = abs(dot(m_v2w[1].xyz, delta));
    if (height > 0.055 || dot(delta, delta) > 0.36)
        return bottom;
    float3 albedo = s_diffuse.Load(int3(texel, 0)).rgb;
#ifdef USE_GAMMA_22
    albedo *= albedo;
#endif
    return albedo;
}

float3 PuddleWater(float3 color, float3 bottom, float3 lighting, int2 pixel,
                   float3 position, float3 normal, float coverage)
{
    float3 incident = normalize(position);
    float3 n = normalize(normal);
    float3 through = refract(incident, n, 1.0 / 1.333);
    float incidence = saturate(-dot(incident, n));
    // Trace to the bed of a shallow layer. The difference in projected ray
    // directions displaces the bed texture while local shadows stay in place.
    // Close to normal incidence the sky contributes little. Resolve the
    // depth profile of the bed here, where its texture is visible through the
    // ripples. The thin bank meets the wet ground continuously.
    float from_above = smoothstep(0.36, 0.88, -dot(m_v2w[1].xyz, incident));
    float depth = coverage * (0.028 + 0.085 * from_above * coverage);
    float3 hit = position + through * (depth / max(0.65, -dot(through, n)));
    float2 projection_scale = float2(m_current[0][0], -m_current[1][1]);
    float2 shift = (hit.xy / max(hit.z, 0.01) - position.xy / max(position.z, 0.01))
                   * projection_scale / max(raster.xy, 0.000001);
    // Limit the offset in angular units, so a resolution change does not
    // magnify the apparent depth. At 1080p the limit ranges from four
    // pixels along the road to eight pixels looking straight into the water.
    float limit = (0.0074 + 0.0074 * from_above * coverage) / max(raster.y, 0.000001);
    shift *= min(1.0, limit * rsqrt(max(dot(shift, shift), 0.000001)));
    [branch] if (max(abs(shift.x), abs(shift.y)) > 0.035)
    {
        int2 corner = pixel + int2(floor(shift));
        float2 fraction = frac(shift);
        float3 top = lerp(PuddleBottomTap(corner, position, bottom),
                          PuddleBottomTap(corner + int2(1, 0), position, bottom), fraction.x);
        float3 lower = lerp(PuddleBottomTap(corner + int2(0, 1), position, bottom),
                            PuddleBottomTap(corner + int2(1, 1), position, bottom), fraction.x);
        color += (lerp(top, lower, fraction.y) - bottom) * lighting * (0.86 * coverage);
    }

    float3 reflectedEye = reflect(incident, n);
    float3 ray = mul((float3x3)m_v2w, reflectedEye);
    ray.y = max(0.015, ray.y);
    float3 sky = lerp(env_s0.SampleLevel(linear_clamp, ray, 0).rgb,
                      env_s1.SampleLevel(linear_clamp, ray, 0).rgb, env_color.w) * env_color.rgb;
    sky *= sky;
    [branch] if (L_material.x > 0.0)
    {
        // Both the opaque capture and this combine use the G-buffer raster centre.
        float2 scale = float2(0.5 * m_current._11, -0.5 * m_current._22);
        float2 center = 0.5 + float2(0.5 * m_current._13, -0.5 * m_current._23) + 0.25 * raster.xy;
        sky = WaterScreenReflection(position, reflectedEye, scale, center, sky);
    }
    float grazing = 1.0 - incidence;
    float fresnel = 0.025 + 0.67 * grazing * grazing * grazing * grazing;
    return lerp(color, sky, fresnel * coverage);
}

#endif
