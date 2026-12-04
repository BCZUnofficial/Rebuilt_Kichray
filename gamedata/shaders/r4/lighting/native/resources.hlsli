
// SM5 reserves this old source parameter name for geometry primitive syntax.
#define point native_source_point
cbuffer LightConstants : register(b2) {
 row_major float4x4 native_light_wvp,m_texgen,m_texgen_J,m_shadow;
 row_major float3x4 m_sunmask;
 float4 m_lmap[2];
 float4 Ldynamic_pos,Ldynamic_dir,Ldynamic_color,native_material;
 float4 native_bounds; // enabled, min, max, reserved
 float4 native_screen; // inverse viewport dimensions, absolute viewport origin
 float4 native_wet_surface_params; // enabled; remaining components reserved
};
#define direction Ldynamic_dir.xyz
#define NATIVE_LIGHT_TEXTURE(n,i) Texture2D native_##n : register(t##i); SamplerState sampler_##n : register(s##i);
NATIVE_LIGHT_TEXTURE(s_position,0)
NATIVE_LIGHT_TEXTURE(s_normal,1)
Texture3D native_s_material : register(t2); SamplerState sampler_s_material : register(s2);
NATIVE_LIGHT_TEXTURE(s_accumulator,3)
NATIVE_LIGHT_TEXTURE(s_lmap,4)
Texture2D<float> native_s_smap : register(t5); SamplerState sampler_s_smap : register(s5);
SamplerComparisonState sampler_shadow_compare : register(s14);
NATIVE_LIGHT_TEXTURE(jitter0,6)
NATIVE_LIGHT_TEXTURE(jitter1,7)
NATIVE_LIGHT_TEXTURE(jitter2,8)
NATIVE_LIGHT_TEXTURE(jitter3,9)
Texture2D<float> native_scene_depth : register(t10);
NATIVE_LIGHT_TEXTURE(s_base,11)
// Common declares helpers used by other shader families. Their resources are
// inactive in every lighting entry and are removed by reflection/compilation.
NATIVE_LIGHT_TEXTURE(s_hemi,12)
#define NATIVE_WET_SURFACE
// Current-frame wet film strength: terrain, props and skinned/HUD surfaces.
// Grass and unsupported/dry pixels are zero in the existing R8 rain target.
Texture2D<float> native_wet_surface : register(t13);
// Private to this pixel invocation; set by the native wrapper before SourcePS.
static uint2 native_wet_surface_pixel = uint2(0, 0);
float4 jitterS;
#define tex2D(s,uv) native_##s.Sample(sampler_##s,(uv).xy)
#define tex3D(s,uv) native_##s.Sample(sampler_##s,(uv).xyz)
#define NATIVE_PROJECT(n) float4 native_project_##n(float4 tc){return native_##n.Sample(sampler_##n,tc.xy/tc.w);}
NATIVE_PROJECT(s_position) NATIVE_PROJECT(s_normal) NATIVE_PROJECT(s_accumulator) NATIVE_PROJECT(s_lmap)
NATIVE_PROJECT(jitter0) NATIVE_PROJECT(jitter1) NATIVE_PROJECT(jitter2) NATIVE_PROJECT(jitter3)
NATIVE_PROJECT(s_base)
float4 native_project_s_smap(float4 tc) {
#ifdef USE_HWSMAP_PCF
 return native_s_smap.SampleCmpLevelZero(sampler_shadow_compare,tc.xy/tc.w,tc.z/tc.w).xxxx;
#else
 return native_s_smap.Sample(sampler_s_smap,tc.xy/tc.w).xxxx;
#endif
}
#define tex2Dproj(s,uv) native_project_##s(uv)
struct NativeLightInterpolants {float4 position:SV_Position;float4 tc:TEXCOORD0;float4 jitter:TEXCOORD1;};
void NativeDepthBounds(float4 position) {
 if(native_bounds.x!=0){float z=native_scene_depth.Load(int3(int2(position.xy),0));clip(z-native_bounds.y);clip(native_bounds.z-z);}
}
