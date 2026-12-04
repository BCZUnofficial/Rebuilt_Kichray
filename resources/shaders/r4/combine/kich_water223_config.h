#ifndef KICH_WATER223_CONFIG_H
#define KICH_WATER223_CONFIG_H
// Matched to native/water.ps. Do not change the tag constants on one side only.
// BGRA8 UNORM, B = positive log depth, A = 1 as a water marker.
#define W223_CODE_MIN 64.0f
#define W223_CODE_MAX 254.0f
#define W223_LOG_RANGE 6.0f
#define W223_MAX_WATER_Z 63.0f
#define W223_ALPHA_MIN 0.985f
#define W223_NEUTRAL (127.0f/255.0f)
#define W223_MAX_RG 0.20f
// Optical path is camera-ray length, not vertical water depth.
#define W223_SHORE_START 0.015f
#define W223_SHORE_END 0.32f
#define W223_MAX_PATH 6.0f
#define W223_ABSORPTION float3(0.33f,0.17f,0.12f)
#define W223_SCATTER_TINT float3(0.55f,0.78f,0.66f)
#define W223_SCATTER_GAIN 0.26f
#define W223_OPTICAL_BLEND 0.58f
// Approximate post-composite caustics, not bottom-only lighting.
#define W223_CAUSTIC_GAIN 0.38f
// 0 normal; 1 cyan=valid, orange=bad depth, purple=B range but no A marker;
// 2 optical path (0..3 m grayscale). Debug colors also appear on other
// distorters if their values match this experimental marker.
// 3: RGB telemetry (log encoded, 0..255 m), R=water view Z,
// G=opaque scene view Z, B=unclamped camera-ray thickness.
// Channel value c = log2(1 + metres)/8; metres = exp2(8*c)-1.
// 4: unbounded raw camera-ray thickness in grayscale, range 0..16 m.
// Refine quantized Z with symmetric samples on the same apparent surface.
#define W225_DEPTH_SMOOTH 1
#define W225_REFRACTION_GAIN 1.25f
#define W225_MAX_OFFSET 0.009f
#define W225_OPTICS_FADE_START 45.0f
// 2.2.6: tighter near-contact treatment; keep distant 2.2.5 behavior.
#define W226_NEAR_START 3.0f
#define W226_NEAR_END 12.0f
#define W226_NEAR_SHORE_START 0.004f
#define W226_NEAR_SHORE_END 0.12f
#define W226_NEAR_ERROR_WEIGHT 0.30f
// The distortion mask can be blended/overwritten by splashes. Repair only
// active pixels bracketed by matching water codes; never fill the entire screen.
#define W226_REPAIR 1
#define W226_REPAIR_SCENE_MAX 35.0f
#define W226_REPAIR_WATER_MAX 18.0f
// Debug 5: unlit caustic potential. 6: green=direct valid, yellow=recovered,
// orange=tagged but invalid, magenta=unrecovered candidate, dark=other.
// Normal = 0.
#define W223_DEBUG 0
#endif
