#ifndef KICH_WATER20_CONFIG_H
#define KICH_WATER20_CONFIG_H

// Geometry: original scale, independent spatial and temporal frequency.
#define W20_WAVE_HEIGHT       0.00625f
#define W20_WAVE_FREQUENCY    4.5f
#define W20_WAVE_TIME_SPEED   0.50f

// UV-space flow. All three layers sample existing textures.
#define W20_TILE_MACRO        0.82f
#define W20_TILE_MID          2.4f
#define W20_TILE_FINE         3.1f
#define W20_FINE_SCALE        1.45f
#define W20_UV_AMP_MID        0.025f
#define W20_UV_AMP_FINE      -0.070f
#define W20_UV_SPEED_MID      0.50f
#define W20_UV_SPEED_FINE     0.72f
#define W20_FLOW_DIRECTION    float2(0.92f, 0.39f)
#define W20_FLOW_MACRO        0.004f
#define W20_FLOW_MID          0.010f
#define W20_FLOW_FINE        -0.007f
#define W20_ENABLE_MACRO      1
#define W20_NORMAL_MACRO      0.32f
#define W20_NORMAL_MID        0.68f
#define W20_NORMAL_FINE       0.50f
#define W20_DETAIL_NEAR      14.0f
#define W20_DETAIL_FAR       75.0f

// Material: legacy base.a is only an artistic inverse-depth / foam proxy.
// It must never directly force the entire water surface opaque.
#define W20_BODY_BRIGHTNESS   0.90f
#define W20_OPTICAL_DEPTH     1.25f
#define W20_ABSORPTION        float3(0.45f, 0.22f, 0.18f)
#define W20_SCATTER_COLOR     float3(0.095f, 0.135f, 0.105f)
#define W20_DEPTH_OPACITY     0.62f
// Opacity of the body (before reflection/foam). Lower = clearer bottom.
#define W20_CLEAR_OPACITY     0.07f
#define W20_TEXTURE_OPACITY   0.055f
#define W20_MAX_BODY_OPACITY  0.38f
#define W20_FOAM_OPACITY      0.50f
// Geometry dominates the Fresnel weight; ripples still steer reflections.
#define W20_FRESNEL_NORMAL_MIX 0.25f
// Diagnostic: 1 outputs transparent black (leave distortion enabled).
#define W20_DEBUG_CLEAR       0
#define W20_BACKSCATTER       0.35f
#define W20_FOAM_AMOUNT       0.24f
#define W20_FOAM_COLOR        float3(0.70f, 0.72f, 0.68f)
#define W20_FOAM_START        0.62f
#define W20_FOAM_END          0.92f

// Specular: perceptual roughness, not alpha. Keep sky-only cubemap convention.
#define W20_ROUGHNESS         0.28f
#define W20_RAIN_ROUGHNESS    0.48f
#define W20_SPEC_AA           0.20f
#define W20_F0                0.020f
#define W20_REFLECTION        0.60f
// 2.0.2: artistic compensation for legacy cubemaps in low sky light.
// Independent of the rain ripple test switch; overcast is still an estimate.
#define W20_OVERCAST_ENV_GAIN 0.55f
#define W20_OVERCAST_ENV_CAP  1.35f
#define W20_ENV_CAP_FLOOR     0.035f
#define W20_OVERCAST_SUN_GAIN 0.15f
#define W20_SUN_VIS_LOW       0.05f
#define W20_SUN_VIS_HIGH      0.22f
#define W20_SUN_SPEC_GAIN     1.0f
#define W20_SUN_SPEC_LIMIT    2.5f
#define W20_SUN_OUTPUT_LIMIT  4.0f
#define W20_SKY_ONLY          1
// 0 = straight alpha (default); 1 = premultiplied alpha, ONLY if pipeline uses it.
#define W20_PREMULTIPLIED     0

// Rain: no verified rain uniform in supplied shaders.
// 0 = off, 1 = legacy overcast heuristic, 2 = force for testing.
#define W20_RAIN_MODE         1
#define W20_RAIN_AMOUNT       1.0f
#define W20_RAIN_STRENGTH     0.28f
#define W20_RAIN_NEAR        10.0f
#define W20_RAIN_FAR         26.0f
#define W20_RAIN_THIRD_LAYER  1

// Distortion keeps s_distort and legacy RG=0.5 neutral convention.
#define W20_DISTORT_POWER     1.15f
// Keep some refraction even where the legacy alpha mask is high.
#define W20_DISTORT_SHALLOW   0.22f
// Maximum magnitude in encoded RG units (before final combine and blending).
#define W20_DISTORT_MAX_OFFSET 0.16f
#define W20_DISTORT_ALPHA     0.50f
#define W20_DISTORT_BLUR      0.0f // preserve detail; old B channel blends toward bloom
#define W20_DISTORT_RAIN      0.16f
// 1 = add TEXCOORD3 to both waterd stages for world-space rain & distance LOD.
// 0 = original waterd interface; still shares all three texture layer UVs.
#define W20_DISTORT_WORLD_RAIN 0

#endif
