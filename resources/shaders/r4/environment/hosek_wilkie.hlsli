// RGB daytime dome distribution, Hošek & Wilkie (2012). The matching CPU
// coefficients and the authors' license are shipped in NativeHosekSky.h.
cbuffer SkyAtmosphere : register(b1)
{
    float4 distribution[10];
    float4 sun_direction_weight;
    float4 sky_rotation; // xy: authored sky yaw; z: fade to the authored horizon.
};

static const float3 skyLuma = float3(0.2126, 0.7152, 0.0722);

// Быстрая аппроксимация acos(x) для диапазона [-1, 1] без тяжелой инструкции GPU
float FastAcos(float x)
{
    float xa = abs(x);
    float res = -0.156583 * xa + 1.57079633;
    res *= sqrt(saturate(1.0 - xa));
    return (x >= 0.0) ? res : (3.14159265 - res);
}

float3 DomeRadiance(float cosTheta, float cosGamma, out float3 sunScatter)
{
    float gamma = FastAcos(cosGamma);
    float cosGamma2 = cosGamma * cosGamma;
    float3 g = distribution[8].rgb;
    float3 d = max(1.0 + g * g - 2.0 * g * cosGamma, 1e-6);
    float3 mie = (1.0 + cosGamma2) * rsqrt(d) / d;
    float3 horizon = 1.0 + distribution[0].rgb * exp(distribution[1].rgb / (cosTheta + 0.01));
    float3 angular = distribution[3].rgb * exp(distribution[4].rgb * gamma)
        + distribution[5].rgb * cosGamma2 + distribution[6].rgb * mie;
    float3 scale = distribution[9].rgb * horizon;

    float3 sideD = 1.0 + g * g;
    float3 sideAngular = distribution[3].rgb * exp(distribution[4].rgb * 1.57079633)
        + distribution[6].rgb * rsqrt(sideD) / sideD;
    sunScatter = max(0.0, scale * (angular - sideAngular)) * saturate(cosGamma);
    return max(0.0, scale * (distribution[2].rgb + angular + distribution[7].rgb * sqrt(cosTheta)));
}


float3 DawnSkyColor(float3 authored, float3 domePosition)
{
    // The horizon vertices' cube coordinates point down. Recover the physical
    // world ray from the sky geometry and the same yaw as EnvironmentRenderNative.
    float3 ray = normalize(float3(sky_rotation.x*domePosition.x + sky_rotation.y*domePosition.z,
        domePosition.y, sky_rotation.x*domePosition.z - sky_rotation.y*domePosition.x));
    float3 sunScatter;
    float3 radiance = DomeRadiance(saturate(ray.y), clamp(dot(ray, sun_direction_weight.xyz), -1.0, 1.0), sunScatter);

    // The existing DDS carries cloud silhouettes and fine luminance contrast.
    // Apply a broad directional color/brightness gain; an opaque dark cloud
    // cannot become a second glowing sky. Eight is the approximate side-sky
    // luminance in the reference model at a clear 8-degree solar elevation.
    float luminance = dot(radiance, skyLuma);
    float brightness = 0.78 + 0.64 * luminance / (8.0 + luminance);
    float3 tint = clamp(radiance / max(luminance, 1e-4), 0.35, 2.0);
    float weight = saturate(sun_direction_weight.w) * smoothstep(-0.05, 0.02, ray.y);
    // Keep the native horizon colour where the evening sky meets fogged terrain.
    weight *= lerp(1.0, smoothstep(0.035, 0.165, ray.y), sky_rotation.z);
    float3 gain = lerp(1.0, brightness*tint, weight);

    // Sky DDS views are UNORM. Work in linear sRGB and hand the result back
    // to sky2's original exposure, authored weather color and MRT packing.
    float3 skyLinear = authored <= 0.04045 ? authored / 12.92 : pow(max(0.0, (authored+0.055) / 1.055), 2.4);
    float skyDetail = sqrt(saturate(dot(skyLinear, skyLuma)));
    skyLinear *= gain;
    // Let the authored texture shape the aureole. Dark silhouettes stay dark,
    // and highlights roll off before the ordinary solar sprite and bloom.
    float3 aureole = sunScatter / (16.0 + dot(sunScatter, skyLuma));
    // The terrain fades to the authored fog color. Taper only the added glow
    // across the lowest eight degrees so the distant skyline still meets it.
    float aboveHorizon = smoothstep(0.0, 0.14, ray.y);
    skyLinear += 0.42 * weight * aboveHorizon * skyDetail * (1.0 - saturate(skyLinear)) * aureole;
    return skyLinear <= 0.0031308 ? skyLinear * 12.92 : 1.055 * pow(max(0.0, skyLinear), 1.0/2.4) - 0.055;
}
