#ifndef R4_RAIN_PARTICLE_VISIBILITY
#define R4_RAIN_PARTICLE_VISIBILITY
#include "r4/shared/level_water_submerged.hlsli"
#include "r4/shared/water_rain_exposure.hlsli"

StructuredBuffer<uint> rain_water_lookup : register(t11);
StructuredBuffer<LevelWaterTriangle> rain_water_triangles : register(t12);

bool RainParticleCovered(float3 world,bool collisionPoint)
{
    // Outside the top-down rain map the engine's collision ray still limits each falling drop.
    float3 projected=WaterRainProjectionAt(world);
    if(WaterRainCoversProjection(projected) &&
        water_rain_depth.SampleCmpLevelZero(water_rain_compare,projected.xy,projected.z)<.5)
        return true;
    [branch] if(world.y<=rain_water_grid.w+abs(W20_WAVE_HEIGHT)){
        // CFORM contacts are on the level's resting water sheet. Live waves only clip flying streaks.
        if(collisionPoint)
            return LevelWaterCollisionSubmerged(world,rain_water_grid.xy,rain_water_grid.z,
                uint2(rain_water_cells.xy),rain_water_lookup,rain_water_triangles);
        return LevelWaterSubmerged(world,timers.x,rain_water_grid.xy,rain_water_grid.z,
            uint2(rain_water_cells.xy),rain_water_lookup,rain_water_triangles);
    }
    return false;
}
#endif
