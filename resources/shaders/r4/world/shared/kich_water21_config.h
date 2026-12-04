#ifndef KICH_WATER21_CONFIG_H
#define KICH_WATER21_CONFIG_H

// 1 = exact previous working reference RGB/alpha and Water 2.0.3 distortion.
// All existing textures remain in use in both modes.
#define W21_REFERENCE_MODE       0

// Additional normal detail, relative to the original two-layer R2 normal.
#define W21_NORMAL_BLEND         0.65f
#define W21_FINE_FOOTPRINT_START 0.025f
#define W21_FINE_FOOTPRINT_END   0.16f
#define W21_RAIN_GAIN            0.65f

// Keep the R2 color composition. These modify the existing terms only.
// BASE_MIX adjusts the artistic color mask, NOT framebuffer transparency.
#define W21_BASE_MIX             1.0f
#define W21_BODY_TINT            float3(1.0f, 1.0f, 1.0f)
#define W21_REFLECTION_GAIN      1.0f
#define W21_OVERCAST_ENV_GAIN    0.85f
#define W21_OVERCAST_ENV_RATIO   2.5f
#define W21_OVERCAST_ENV_FLOOR   0.08f
#define W21_GGX_GAIN             0.35f
// Limit the extra direct specular relative to the original vertex lighting.
#define W21_GGX_MAX              0.18f

// Refraction: existing RG encoding (neutral .5), existing alpha .5.
// Gain relative to the Water 2.0.3 distortion; capped in encoded RG units.
#define W21_REFRACTION_GAIN      1.35f
#define W21_REFRACTION_MIN       0.32f
#define W21_REFRACTION_MAX       0.18f

// 2.2.8: only normal water; requires alpha blending in the material.
// 0 = transparent, 1 = opaque. The existing R2 RGB formula is unchanged.
#define W228_OPACITY_NEAR        0.25f
#define W228_TEXTURE_OPACITY     0.10f
#define W228_OPACITY_GRAZING     0.85f

float KichWater21FineFade(float2 uv)
{
    float footprint = max(length(ddx(uv)), length(ddy(uv)));
    return 1.0f - smoothstep(W21_FINE_FOOTPRINT_START,
                             W21_FINE_FOOTPRINT_END, footprint);
}
#endif
