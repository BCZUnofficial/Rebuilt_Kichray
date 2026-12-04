#ifndef XR_NATIVE_ENVIRONMENT_SUPPORT_H
#define XR_NATIVE_ENVIRONMENT_SUPPORT_H
#pragma once
#include "NativeRenderResourcesDX11.h"
#include "NativeRenderStartup.h"
#include "NativeEnvironmentGPU.h"
#include "RenderBackendStatistics.h"

RenderBackendStatistics& NativeStatisticsDX11();

struct NativeEnvironmentFogDX11 { float color[4]; float parameters[4]; };
NativeEnvironmentFogDX11& NativeEnvironmentFog();

inline void NativeEnvironmentCheck(HRESULT hr, const char* operation, const NativeEnvironmentGPU& gpu)
{
    if (FAILED(hr)) Msg("! native environment %s: HRESULT 0x%08x: %s", operation, unsigned(hr), gpu.Error());
    R_ASSERT2(SUCCEEDED(hr), operation);
}

inline NativeEnvironmentFrameDX11 NativeEnvironmentFrame(const Fmatrix& world)
{
    NativeEnvironmentFrameDX11 frame = {};
    Fmatrix wv, wvp;
    wv.mul_43(NativeViewMatrixDX11(),world);
    wvp.mul(NativeProjectionMatrixDX11(),wv);
    CopyMemory(frame.wvp,&wvp,sizeof(wvp));
    const float t=Device.fTimeGlobal;
    frame.timers[0]=t; frame.timers[1]=t*10; frame.timers[2]=t/10; frame.timers[3]=_sin(t);
    CopyMemory(frame.fog_color,NativeEnvironmentFog().color,sizeof(frame.fog_color));
    CopyMemory(frame.fog_parameters,NativeEnvironmentFog().parameters,sizeof(frame.fog_parameters));
    return frame;
}

inline void NativeEnvironmentCount(u32 vertices, u32 indices)
{
    RenderBackendStatistics& stats=NativeStatisticsDX11();
    stats.verts+=vertices; stats.polys+=indices/3; ++stats.calls;
}

class NativeEnvironmentTextureRef
{
    NativeTextureDX11* value;
public:
    NativeEnvironmentTextureRef() : value(0) {}
    explicit NativeEnvironmentTextureRef(NativeTextureDX11* input) : value(input)
    { if(value) NativeResourcesDX11().RetainTexture(value); }
    NativeEnvironmentTextureRef(const NativeEnvironmentTextureRef& other) : value(other.value)
    { if(value) NativeResourcesDX11().RetainTexture(value); }
    ~NativeEnvironmentTextureRef() { NativeResourcesDX11().ReleaseTexture(value); }
    NativeEnvironmentTextureRef& operator=(const NativeEnvironmentTextureRef& other)
    {
        NativeTextureDX11* replacement=other.value;
        if(replacement) NativeResourcesDX11().RetainTexture(replacement);
        NativeResourcesDX11().ReleaseTexture(value); value=replacement; return *this;
    }
    NativeTextureDX11* Get() const { return value; }
    void Reset() { NativeResourcesDX11().ReleaseTexture(value); }
    void Create(LPCSTR name)
    {
        NativeTextureDX11* replacement=NativeResourcesDX11().AcquireTexture(name);
        NativeResourcesDX11().ReleaseTexture(value); value=replacement;
    }
};

inline ID3D11ShaderResourceView* NativeEnvironmentTextureView(NativeTextureDX11* texture, LPCSTR diagnostic)
{
    R_ASSERT2(texture,diagnostic);
    NativeResourcesDX11().PrepareTexture(*texture,Device.dwTimeContinual);
    ID3D11ShaderResourceView* view=NativeResourcesDX11().TextureView(*texture);
    R_ASSERT2(view,diagnostic);
    return view;
}

#endif
