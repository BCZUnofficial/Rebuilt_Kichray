#ifndef KICH_WATER22_CONFIG_H
#define KICH_WATER22_CONFIG_H

// EXPERIMENT: signed water depth tag in the existing distortion B channel.
// No new resource slots or interpolators. Set 0 to restore the old path.
#define W22_ENABLE_DEPTH_TAG 1
// Expected effective blend: B = srcB * weight + clearB * (1 - weight).
// 0.50 assumes standard alpha blending, not yet verified for this renderer.
// Use 1.0 only if the water distortion pass overwrites B.
#define W22_TAG_BLEND_WEIGHT 0.50f
#define W22_TAG_CLEAR_B      0.0f
#define W22_TAG_BIAS         0.25f
#define W22_TAG_SPAN         0.70f
#define W22_TAG_LOG_RANGE    9.0f
#define W22_MAX_WATER_Z      500.0f
#define W22_DEPTH_TOLERANCE  0.04f

// Length along the camera ray, in scene units (normally meters).
#define W22_SHORE_START      0.015f
#define W22_SHORE_END        0.30f
#define W22_MAX_OPTICAL_PATH 6.0f
#define W22_ABSORPTION       float3(0.18f,0.09f,0.07f)
#define W22_SCATTER_TINT     float3(0.65f,0.85f,0.73f)
#define W22_SCATTER_GAIN     0.20f
// Applied to the already composited water/scene, not an isolated transmission term.
#define W22_OPTICAL_BLEND    0.65f

// Approximate caustics from the Jacobian of the existing refraction field.
// No direct sun visibility or bottom-only shading is available in this pass.
#define W22_ENABLE_CAUSTICS  1
#define W22_CAUSTIC_GAIN     0.09f

// 0 normal; 1 cyan=valid depth tag, orange=negative but invalid;
// 2 depth difference (dark=shallow; light=deep), tinted over the scene.
#define W22_DEBUG            1

float KichWater22Encode(float viewZ)
{
    float u = saturate(log2(1.0f + max(viewZ,0.0f)) / W22_TAG_LOG_RANGE);
    return -(W22_TAG_BIAS + W22_TAG_SPAN*u);
}

#endif
