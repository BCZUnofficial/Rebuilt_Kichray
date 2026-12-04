#ifndef WATER_SURFACE_CONFIG_H
#define WATER_SURFACE_CONFIG_H

// Geometry displacement stays small; texture layers drift independently.
#define WATER_WAVE_HEIGHT        0.00625f
#define WATER_WAVE_FREQUENCY     4.5f
#define WATER_WAVE_TIME_SPEED    0.50f
#define WATER_TILE_MACRO         0.82f
#define WATER_TILE_MID           2.4f
#define WATER_TILE_FINE          3.1f
#define WATER_FINE_SCALE         1.45f
#define WATER_UV_AMP_MID          0.025f
#define WATER_UV_AMP_FINE        -0.070f
#define WATER_UV_SPEED_MID        0.50f
#define WATER_UV_SPEED_FINE       0.72f
#define WATER_FLOW_MACRO_DIRECTION float2(0.95f, 0.31f)
#define WATER_FLOW_MID_DIRECTION   float2(0.57f, 0.82f)
#define WATER_FLOW_FINE_DIRECTION  float2(-0.82f, 0.57f)
#define WATER_FLOW_MACRO         0.0035f
#define WATER_FLOW_MID           0.0090f
#define WATER_FLOW_FINE          0.0065f

// Shared world-XZ patterns, independent of material UV charts.
// Frequencies are radians per pattern unit; world units are scaled below.
// The broad waves affect shading normals, not vertex displacement.
#define WATER_PATTERN_WORLD_SCALE 0.50f
#define WATER_SWELL_DIRECTION0   float2(0.94f, 0.342f)
#define WATER_SWELL_DIRECTION1   float2(0.342f, -0.94f)
#define WATER_SWELL_DIRECTION2   float2(-0.80f, 0.60f)
#define WATER_SWELL_FREQUENCY    float3(0.84f, 1.31f, 2.03f)
#define WATER_SWELL_SPEED        float3(0.35f, 0.22f, 0.146f)
#define WATER_SWELL_PHASE        float3(0.0f, 1.7f, 4.1f)
#define WATER_SWELL_SLOPE        float3(0.075f, 0.050f, 0.025f)
#define WATER_SWELL_REFRACTION   0.40f

// Slowly bending world-XZ ripple bands; mean amplitude multiplier is one.
#define WATER_BAND_DIRECTION     float2(-0.31f, 0.95f)
#define WATER_BAND_BEND_DIRECTION float2(0.74f, -0.67f)
#define WATER_BAND_FREQUENCY     0.90f
#define WATER_BAND_SPEED         0.045f
#define WATER_BAND_BEND_FREQUENCY 0.31f
#define WATER_BAND_BEND_SPEED    0.027f
#define WATER_BAND_BEND          0.70f
#define WATER_BAND_STRENGTH      float2(0.22f, 0.34f)

// Phase change per pixel, in radians. Filter broad waves and bands as well.
#define WATER_PATTERN_FADE_START 0.94f
#define WATER_PATTERN_FADE_END   2.80f

// Both water passes use the same screen-footprint fade for each layer.
#define WATER_ENABLE_MACRO       1
#define WATER_NORMAL_MACRO       0.32f
#define WATER_NORMAL_MID         0.68f
#define WATER_NORMAL_FINE        0.50f
#define WATER_NORMAL_BLEND       0.65f
#define WATER_MID_FADE_START      0.025f
#define WATER_MID_FADE_END        0.16f
#define WATER_FINE_FADE_START     0.025f
#define WATER_FINE_FADE_END       0.16f

// One geometric view-angle response drives reflection and straight alpha.
#define WATER_REFLECTION_NEAR    0.15f
#define WATER_REFLECTION_GRAZING 0.40f
#define WATER_REFLECTION_GAIN    1.0f
#define WATER_BASE_MIX           1.0f
#define WATER_BASE_MIX_GRAZING   0.90f
#define WATER_BODY_TINT          float3(1.0f, 1.0f, 1.0f)
#define WATER_OPACITY_NEAR       0.25f
#define WATER_TEXTURE_OPACITY    0.10f
#define WATER_OPACITY_GRAZING   0.85f

// Preserve the existing overcast brightness limits.
#define WATER_OVERCAST_ENV_GAIN  0.85f
#define WATER_OVERCAST_ENV_RATIO 2.5f
#define WATER_OVERCAST_ENV_FLOOR 0.08f
#define WATER_OVERCAST_SUN_GAIN  0.15f

// Solar GGX. LOD roughness compensates for filtered-out normal detail;
// it affects the sun highlight, not cubemap mip selection.
#define WATER_ROUGHNESS          0.28f
#define WATER_RAIN_ROUGHNESS     0.48f
#define WATER_LOD_ROUGHNESS      0.38f
#define WATER_SPEC_AA            0.20f
#define WATER_F0                 0.020f
#define WATER_SUN_VIS_LOW        0.05f
#define WATER_SUN_VIS_HIGH       0.22f
#define WATER_SUN_SPEC_GAIN      1.0f
#define WATER_SUN_SPEC_LIMIT     2.5f
#define WATER_GGX_GAIN           0.35f
#define WATER_GGX_MAX            0.18f

// Existing rain estimate: 0 off, 1 overcast heuristic, 2 forced.
// Mode 1 is not a measurement of actual weather rain intensity.
#define WATER_RAIN_MODE          1
#define WATER_RAIN_AMOUNT        1.0f
#define WATER_RAIN_STRENGTH      0.28f
#define WATER_RAIN_GAIN          0.65f
#define WATER_RAIN_NEAR         10.0f
#define WATER_RAIN_FAR          26.0f
#define WATER_RAIN_THIRD_LAYER   1

// Refraction of the existing scene. The limit is in encoded RG units.
// Shared distortion channels retain their original meaning.
#define WATER_REFRACTION_STRENGTH 1.38f
#define WATER_REFRACTION_MIN      0.32f
#define WATER_REFRACTION_LIMIT    0.14f
#define WATER_DISTORT_ALPHA       0.50f
#define WATER_DISTORT_BLUR        0.0f

#endif
