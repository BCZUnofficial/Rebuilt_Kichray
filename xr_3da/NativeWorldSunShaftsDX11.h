#pragma once
#include <windows.h>
#include <cstdint>

class NativeDeviceDX11;
struct ID3D11ShaderResourceView;
struct ID3D11RenderTargetView;
struct ID3D11SamplerState;

// Optional DX11 volumetric owner. All inputs are borrowed for the duration of
// each call. The original-direction map is consumed before local atlas writes.
class NativeWorldSunShaftsDX11
{
public:
    struct Frame
    {
        std::uint32_t id=0,width=0,height=0,shadow_size=0;
        bool hardware_shadow=true;
        float shadow[16]={}; // Eye space to the original-direction shadow map.
        float inverse_projection[2]={}; // Centered SoC camera projection.
        float sun_color[3]={},intensity=0,ray_far=0;
    };
    struct Statistics
    {
        std::uint64_t shader_compiles=0,target_creates=0,raymarch_draws=0,
            composite_draws=0,constant_uploads=0;
    };
    explicit NativeWorldSunShaftsDX11(NativeDeviceDX11&);
    ~NativeWorldSunShaftsDX11();
    NativeWorldSunShaftsDX11(const NativeWorldSunShaftsDX11&)=delete;
    NativeWorldSunShaftsDX11& operator=(const NativeWorldSunShaftsDX11&)=delete;

    // Lazy initialization: zero intensity/color returns before any GPU access.
    // Full-cleared original-direction map; borrowed only during this call.
    // No shadow copy/allocation. Call immediately after its caster pass, before
    // shared solar storage is reused.
    HRESULT Render(const Frame&,ID3D11ShaderResourceView* position,
        ID3D11ShaderResourceView* raw_depth,ID3D11ShaderResourceView* shadow,
        ID3D11ShaderResourceView* jitter0,ID3D11SamplerState* jitter_sampler);
    // Same-frame only. Blends bounded scattering into low RGB; alpha is kept.
    // Scene high remains unchanged for the original Bloom/luminance pipeline.
    // Restores output/depth/blend/raster/viewport state for the following PP UI.
    HRESULT Composite(std::uint32_t frame,ID3D11ShaderResourceView* raw_depth,ID3D11ShaderResourceView* tonemap,
        ID3D11RenderTargetView* low);
    void ReleaseTargets();
    Statistics ReadStatistics()const;
    const char* LastDiagnostic()const;
private:
    struct Impl;Impl* impl_;
};
