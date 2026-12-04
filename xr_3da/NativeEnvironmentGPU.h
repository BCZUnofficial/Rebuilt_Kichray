#ifndef XR_NATIVE_ENVIRONMENT_GPU_H
#define XR_NATIVE_ENVIRONMENT_GPU_H
#pragma once
#include "NativeDeviceDX11.h"
#include "NativeLevelWaterViewDX11.h"
#include "NativeWorldGeometryDX11.h"

struct ID3D11ShaderResourceView;

struct NativeRainLightingDX11
{
    float eye_position[4], sky[4], sun_direction[4], sun_color[4];
    float torch_position_range[4], torch_direction_cos[4], torch_color[4];
};

// R4 sky pass only. float4 packing matches SkyAtmosphere at PS b1.
struct NativeSkyAtmosphereDX11
{
    float coefficients[10][4];     // RGB distribution coefficients, then RGB radiance.
    float sun_direction_weight[4]; // xyz: world direction towards sun, w: weather blend.
    float sky_rotation[4];         // cos(yaw), sin(yaw) of the authored sky mesh.
};

struct NativeEnvironmentFrameDX11
{
    float wvp[16];
    float timers[4];
    float material[4];
    float fog_color[4];
    float fog_parameters[4];
    NativeRainLightingDX11 rain;
    float rain_water_grid[4], rain_water_cells[4]; // XZ origin, inverse cell, maximum Y; XY dimensions
};

struct NativeEnvironmentStateDX11
{
    unsigned blend_mode = 0;
    unsigned alpha_ref = 0;
    unsigned max_anisotropy = 1;
    float mip_bias = 0;
    bool z_test = true;
    bool z_write = false;
    bool clamp = true;
    bool cull_none = false;
    bool fog = false;
};

// Render-thread scope for source ZENABLE and inherited CULL_NONE.
// R2 combine disables it across Environment::RenderSky, including the sun sprite.
// Nested scopes restore their caller; ordinary sky/cloud/effect defaults stay intact.
class NativeEnvironmentStateScopeDX11
{
    bool previous_depth;
    bool previous_cull_none;
    NativeEnvironmentStateScopeDX11(const NativeEnvironmentStateScopeDX11&) = delete;
    NativeEnvironmentStateScopeDX11& operator=(const NativeEnvironmentStateScopeDX11&) = delete;
public:
    NativeEnvironmentStateScopeDX11(bool depth_enabled, bool cull_none);
    ~NativeEnvironmentStateScopeDX11();
};

// Borrow current-frame receivers only during the environment forward draw.
struct NativeRainImpactSurfaceScopeDX11
{
    ID3D11ShaderResourceView* const position;
    ID3D11ShaderResourceView* const albedo;
    ID3D11ShaderResourceView* const puddles;
    NativeLevelWaterViewDX11 water;
    NativeWorldGeometryDX11::WaterRainView rain;
    NativeRainImpactSurfaceScopeDX11(ID3D11ShaderResourceView* position,
        ID3D11ShaderResourceView* albedo, ID3D11ShaderResourceView* puddles,
        NativeLevelWaterViewDX11 water, NativeWorldGeometryDX11::WaterRainView rain);
    ~NativeRainImpactSurfaceScopeDX11();
    NativeRainImpactSurfaceScopeDX11(const NativeRainImpactSurfaceScopeDX11&)=delete;
    NativeRainImpactSurfaceScopeDX11& operator=(const NativeRainImpactSurfaceScopeDX11&)=delete;
private:
    const NativeRainImpactSurfaceScopeDX11* previous;
};

// Isolated native GPU implementation; CPU adapters retain all SoC vertex math.
// Input strides: sky40, clouds20, effects24. Packed colors are source D3DCOLOR.
class NativeEnvironmentGPU
{
    struct Impl;
    Impl* impl;
    NativeEnvironmentGPU(const NativeEnvironmentGPU&) = delete;
    NativeEnvironmentGPU& operator=(const NativeEnvironmentGPU&) = delete;
public:
    enum class Effect { Standard=2, LitRainStreak, RainSplash, PlainRainStreak };
    explicit NativeEnvironmentGPU(NativeDeviceDX11& device);
    ~NativeEnvironmentGPU();
    HRESULT Initialize();
    const char* Error() const;
    // Crown and ring each use two loops of shared vertices. Four airborne beads are quads.
    enum { ImpactSides=16, ImpactBeads=4, ImpactVertexCount=4*ImpactSides+4*ImpactBeads,
        ImpactIndexCount=12*ImpactSides+6*ImpactBeads };
    HRESULT DrawRainImpacts(const NativeEnvironmentFrameDX11& frame, const void* instances, unsigned count);
    HRESULT DrawSky(const NativeEnvironmentFrameDX11& frame, const void* vertices, unsigned count,
        const unsigned short* indices, unsigned index_count, ID3D11ShaderResourceView* a,
        ID3D11ShaderResourceView* b, ID3D11ShaderResourceView* tonemap, float mip_bias,
        const NativeSkyAtmosphereDX11* atmosphere = nullptr);
    HRESULT DrawClouds(const NativeEnvironmentFrameDX11& frame, const void* vertices, unsigned count,
        const unsigned short* indices, unsigned index_count, ID3D11ShaderResourceView* a,
        ID3D11ShaderResourceView* b, ID3D11ShaderResourceView* tonemap,
        unsigned max_anisotropy, float mip_bias);
    HRESULT DrawEffect(const NativeEnvironmentFrameDX11& frame, const NativeEnvironmentStateDX11& state,
        const void* vertices, unsigned count, const unsigned short* indices, unsigned index_count,
        ID3D11ShaderResourceView* texture, Effect effect = Effect::Standard);
};

#endif
