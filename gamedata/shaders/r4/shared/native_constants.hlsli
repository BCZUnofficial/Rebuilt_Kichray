
cbuffer WorldConstants : register(b0) {
 row_major float3x4 m_W, m_V;
 row_major float4x4 m_P;
 row_major float3x4 m_WV;
 row_major float4x4 m_VP, m_WVP;
 float4 timers, fog_plane, fog_params, fog_color;
 float3 L_sun_color; float pad_sun_color;
 float3 L_sun_dir_w; float pad_sun_w;
 float3 L_sun_dir_e; float pad_sun_e;
 float4 L_hemi_color, L_ambient;
 float3 eye_position; float pad_eye;
 float3 eye_direction; float pad_direction;
 float3 eye_normal; float pad_normal;
 float4 dt_params, L_material;
 row_major float3x4 m_xform, m_xform_v;
 float4 consts, c_scale, c_bias, wind, wave;
 float2 c_sun; float2 pad_sun;
 float4 native_raster;
 float4 native_wetness; // x: encoded object film; y: encoded view-owner film
 uint4 hud_rain_mask[4], hud_rain_prefix[4];
 uint4 hud_rain_time; // current tick, cumulative outdoor rain ticks, first valid tick, reserved
};
cbuffer WorldBones : register(b1) { float4 sbones_array[234]; };
