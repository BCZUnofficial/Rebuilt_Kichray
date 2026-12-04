#ifndef R4_WATER_WAVE_FIELD
#define R4_WATER_WAVE_FIELD
#include "r4/shared/water_wave_parameters.h"
// Three stationary world-space wave vectors. Weather changes their travel
// speeds and amplitudes without rotating the field around the world origin.
static const float2 WaterWaveDirection0 = float2(WATER_WAVE_DIR0_XZ);
static const float2 WaterWaveDirection1 = float2(WATER_WAVE_DIR1_XZ);
static const float2 WaterWaveDirection2 = float2(WATER_WAVE_DIR2_XZ);
static const float3 WaterWaveFrequency = float3(WATER_WAVE_K_XYZ);

float3 WaterWavePhases(float2 worldXZ, float3 accumulatedPhase)
{
    float3 distances = float3(dot(worldXZ, WaterWaveDirection0),
                              dot(worldXZ, WaterWaveDirection1),
                              dot(worldXZ, WaterWaveDirection2));
    return distances * WaterWaveFrequency - accumulatedPhase + float3(0,1.7f,4.1f);
}

float3 WaterWaveAmplitudes(float2 windXZ)
{
    float3 alignment = float3(dot(windXZ, WaterWaveDirection0),
                              dot(windXZ, WaterWaveDirection1),
                              dot(windXZ, WaterWaveDirection2));
    return float3(0.075f, 0.050f, 0.025f) * (1.0f + 0.75f * alignment * alignment);
}

float2 WaterWaveHorizontal(float3 components)
{
    return WaterWaveDirection0 * components.x + WaterWaveDirection1 * components.y +
           WaterWaveDirection2 * components.z;
}

float2 WaterWaveSlope(float3 phase, float3 amplitude)
{
    return WaterWaveHorizontal(amplitude * sin(phase));
}
#endif
