
cbuffer EnvironmentFrame : register(b0) {
    row_major float4x4 wvp;
    float4 timers;
    float4 material;
    float4 fog_color;
    float4 fog_parameters;
    float4 rain_eye, rain_sky, rain_sun_direction, rain_sun_color;
    float4 rain_torch_position_range, rain_torch_direction_cos, rain_torch_color;
    float4 rain_water_grid, rain_water_cells;
};
TextureCube sky0 : register(t0);
TextureCube sky1 : register(t1);
Texture2D cloud0 : register(t0);
Texture2D cloud1 : register(t1);
Texture2D base_texture : register(t0);
Texture2D tonemap : register(t2);
SamplerState surface0 : register(s0);
SamplerState surface1 : register(s1);
SamplerState tonemap_surface : register(s2);

struct SkyIn { float3 p:POSITION; float4 c:COLOR0; float3 uv0:TEXCOORD0; float3 uv1:TEXCOORD1; };
struct SkyOut { float4 p:SV_Position; float4 c:COLOR0; float3 uv0:TEXCOORD0; float3 uv1:TEXCOORD1;
    float3 dome_position:TEXCOORD2; };

struct SkyTargets { float4 low:SV_Target0; float4 high:SV_Target1; };

struct CloudsIn { float3 p:POSITION; float4 dir:COLOR0; float4 c:COLOR1; };
struct CloudsOut { float4 p:SV_Position; float4 c:COLOR0; float2 uv0:TEXCOORD0; float2 uv1:TEXCOORD1; };


struct EffectIn { float3 p:POSITION; float4 c:COLOR0; float2 uv:TEXCOORD0;
#ifdef R4_RAIN_SPLASH
    float3 contact:TEXCOORD1;
#endif
};
struct EffectOut { float4 p:SV_Position; float4 c:COLOR0; float2 uv:TEXCOORD0; float eye_z:TEXCOORD1;
#ifdef R4_PLAIN_RAIN_STREAK
    float3 world:TEXCOORD2;
#endif
};


