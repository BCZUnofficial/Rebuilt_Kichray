#ifndef WATER_SURFACE_CONFIG_H
#define WATER_SURFACE_CONFIG_H

// Geometry displacement stays small; texture layers drift independently.
#define WATER_WAVE_HEIGHT        0.00625f
#define WATER_WAVE_FREQUENCY     4.5f
#define WATER_WAVE_TIME_SPEED    0.50f
#define WATER_TILE_MACRO         0.82f
#define WATER_TILE_MID           2.4f
#define WATER_TILE_FINE          3.1f
#include "r4/shared/water_detail_config.hlsli"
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

// World-XZ ripple bands. The broad waves shared with caustics are configured in
// r4/shared/water_wave_field.hlsli and water_wave_parameters.h. Their travel
// speed is integrated by NativeWaterWeather in the R4 renderer.
#define WATER_PATTERN_WORLD_SCALE 0.50f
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
#define WATER_REFLECTION_NEAR    0.38f
#define WATER_REFLECTION_GRAZING 0.52f
#define WATER_REFLECTION_GAIN    1.25f
#define WATER_BASE_MIX           1.0f
#define WATER_BASE_MIX_GRAZING   0.90f
#define WATER_BODY_TINT          float3(1.0f, 1.0f, 1.0f)
#define WATER_OPACITY_NEAR       0.25f
#define WATER_TEXTURE_OPACITY    0.10f
#define WATER_OPACITY_GRAZING   0.85f

#define WATER_OVERCAST_SUN_GAIN  0.15f

// Angular spread of direct sunlight/moonlight across the resolved wave slopes.
#define WATER_GLINT_DETAIL       0.63f
#define WATER_GLINT_SWELL        1.60f
#define WATER_GLINT_RAIN         0.45f
#define WATER_GLINT_CREST_ASPECT 1.60f
#define WATER_ROUGHNESS          0.22f
#define WATER_RAIN_ROUGHNESS     0.39f
#define WATER_LOD_ROUGHNESS      0.31f
#define WATER_SPEC_AA            0.20f
#define WATER_F0                 0.020f
#define WATER_GLINT_GAIN         1.35f
#define WATER_GLINT_PEAK         1.55f

// Fine normal and rain settings are shared with underwater lighting.

// Refraction of the existing scene. The limit is in encoded RG units.
// Shared distortion channels retain their original meaning.
#define WATER_REFRACTION_STRENGTH 1.38f
#define WATER_REFRACTION_MIN      0.32f
#define WATER_REFRACTION_LIMIT    0.14f
#define WATER_DISTORT_ALPHA       0.50f
#define WATER_DISTORT_BLUR        0.0f

#endif
