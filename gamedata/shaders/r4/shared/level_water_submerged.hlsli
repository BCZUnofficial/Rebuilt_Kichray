#ifndef R4_LEVEL_WATER_SUBMERGED
#define R4_LEVEL_WATER_SUBMERGED

#include "r4/shared/level_water_geometry.hlsli"
#include "r4/shared/water_vertex_displacement.hlsli"

bool LevelWaterTestSubmerged(float3 receiver, float seconds, bool collisionPoint, float2 origin, float inverseCell,
    uint2 cells, StructuredBuffer<uint> lookup, StructuredBuffer<LevelWaterTriangle> triangles)
{
    if (any(cells == 0u)) return false;
    int2 cell = int2(floor((receiver.xz - origin) * inverseCell));
    if (any(cell < 0) || any(cell >= int2(cells))) return false;
    uint slot = uint(cell.y) * cells.x + uint(cell.x);
    uint first = lookup[slot], end = lookup[slot + 1];
    [loop] for (uint i = first; i < end; ++i)
    {
        LevelWaterTriangle tri = triangles[lookup[i]];
        float restHeight;
        if (!LevelWaterHeight(tri, receiver.xz, restHeight)) continue;
        float above = receiver.y - restHeight;
        if (collisionPoint)
        {
            // A physical raindrop hits the level's stationary collision mesh.
            // Keep water contacts despite sub-millimetre differences between meshes.
            if (above < -0.001f) return true;
            continue;
        }
        if (above <= -abs(W20_WAVE_HEIGHT)) return true;
        [branch] if (above <= abs(W20_WAVE_HEIGHT))
        {
            // The water VS moves vertices. The rasterized waterline interpolates their heights.
            float3 heights = float3(KichWaterWaveHeight(tri.a, seconds), KichWaterWaveHeight(tri.b, seconds),
                KichWaterWaveHeight(tri.c, seconds));
            if (above <= dot(LevelWaterWeights(tri, receiver.xz), heights)) return true;
        }
    }
    return false;
}

bool LevelWaterSubmerged(float3 receiver, float seconds, float2 origin, float inverseCell,
    uint2 cells, StructuredBuffer<uint> lookup, StructuredBuffer<LevelWaterTriangle> triangles)
{
    return LevelWaterTestSubmerged(receiver, seconds, false, origin, inverseCell, cells, lookup, triangles);
}

bool LevelWaterCollisionSubmerged(float3 receiver, float2 origin, float inverseCell,
    uint2 cells, StructuredBuffer<uint> lookup, StructuredBuffer<LevelWaterTriangle> triangles)
{
    return LevelWaterTestSubmerged(receiver, 0.0f, true, origin, inverseCell, cells, lookup, triangles);
}

#endif
