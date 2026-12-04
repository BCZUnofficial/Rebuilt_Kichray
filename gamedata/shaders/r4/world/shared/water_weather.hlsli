#ifndef R4_WATER_WEATHER
#define R4_WATER_WEATHER
cbuffer WaterSurfaceLight : register(b4)
{
    float4 water_sky_color, water_sky_rotation; // rotation.xy = cos/sin yaw; z = 100-second rain epoch
    float4 water_torch_position_range, water_torch_direction_cos, water_torch_color;
    float4 water_weather;    // filtered density at impact, normalized world wind XZ, ring clock
    float4 water_wave_phase; // integrated wave phase in radians, seconds since rain stopped (-1 during rain)
    float4 water_step_bounds;
    uint4 water_step_count;
    float4 water_step_center_radius[16];
    float4 water_step_profile[16];
};
#endif
