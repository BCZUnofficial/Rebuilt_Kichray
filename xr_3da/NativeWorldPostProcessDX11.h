#pragma once
#include <windows.h>
#include <cstdint>
#include "NativeWorldPostProcessSource.h"

class NativeDeviceDX11;
class NativeWorldGeometryDX11;
class NativeWorldVertexStreamDX11;
struct ID3D11ShaderResourceView;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;

// Independent literal SoC complex-PP GPU service. Owns programs/states only;
// inputs/output and the common world vertex ring are borrowed per call.
class NativeWorldPostProcessDX11
{
public:
    struct Inputs
    {
        ID3D11ShaderResourceView* scene=nullptr; // Actual rt_Color, after final+flares.
        ID3D11ShaderResourceView* noise=nullptr; // Actual fx/fx_noise2; no substitute.
        ID3D11RenderTargetView* output=nullptr;  // Base target.
        ID3D11DepthStencilView* depth=nullptr;   // Source base ZB.
        std::uint32_t width=0,height=0;
        float mip_bias=0;
    };
    struct Statistics
    {
        std::uint64_t draws=0,shader_compiles=0,constant_uploads=0;
    };
    NativeWorldPostProcessDX11(NativeDeviceDX11&,NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldPostProcessDX11();
    NativeWorldPostProcessDX11(const NativeWorldPostProcessDX11&)=delete;
    NativeWorldPostProcessDX11& operator=(const NativeWorldPostProcessDX11&)=delete;
    HRESULT Initialize();
    // Inherits raster state (cull/fill/scissor), stencil and color-write mask,
    // exactly as source s_postprocess. No clears or persistent backbuffer refs.
    HRESULT Render(const native_postprocess_source::Packed&,const Inputs&);
    void Destroy();
    Statistics ReadStatistics()const;
    const char* LastDiagnostic()const;
private:
    struct Impl;Impl* impl_;
};
