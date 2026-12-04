#ifndef NATIVE_RAIN_LEVEL_WATER
#define NATIVE_RAIN_LEVEL_WATER

#include "r4/shared/level_water_geometry.hlsli"
#include "r4/shared/water_vertex_displacement.hlsli"

// x is exposure to fresh drops, y is the retained material film. Distances
// are metres above the visible water sheet, including its vertex displacement.
float2 RainReceiverContact(float3 receiver)
{
    const float filmCutoff = -0.18;
    const float dryLandHeight = 0.07;
    if (any(water_cells == 0u)) return 1.0;
    int2 cell = int2(floor((receiver.xz - water_origin) * water_inverse_cell));
    if (any(cell < 0) || any(cell >= int2(water_cells))) return 1.0;

    uint slot = uint(cell.y) * water_cells.x + uint(cell.x);
    uint first = water_lookup[slot], end = water_lookup[slot + 1];
    float clearance = dryLandHeight;
    [loop] for (uint i = first; i < end; ++i)
    {
        LevelWaterTriangle tri = water_triangles[water_lookup[i]];
        float restHeight;
        if (!LevelWaterHeight(tri, receiver.xz, restHeight)) continue;
        float rest = receiver.y - restHeight;
        if (rest <= filmCutoff - abs(W20_WAVE_HEIGHT)) return 0.0;
        [branch] if (rest < clearance + abs(W20_WAVE_HEIGHT))
        {
            float3 offsets = float3(KichWaterWaveHeight(tri.a, weather.z),
                KichWaterWaveHeight(tri.b, weather.z), KichWaterWaveHeight(tri.c, weather.z));
            clearance = min(clearance, rest - dot(LevelWaterWeights(tri, receiver.xz), offsets));
        }
    }
    return float2(smoothstep(0.0, dryLandHeight, clearance),
        smoothstep(filmCutoff, dryLandHeight, clearance));
}
#endif
