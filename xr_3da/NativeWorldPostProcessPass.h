#pragma once
#include "NativeWorldPostProcessDX11.h"
class NativeWorldScene;
class NativeRenderResourcesDX11;

// Engine state/texture/RNG adapter. The scene owns this longer than its frame
// consumers; the device/core/shared world ring outlive this owner.
class NativeWorldPostProcessPass
{
public:
    NativeWorldPostProcessPass(NativeWorldScene&,NativeDeviceDX11&,NativeRenderResourcesDX11&);
    ~NativeWorldPostProcessPass();
    void Create();
    void ResetBegin();
    void ResetEnd();
    void Destroy();
    native_postprocess_source::Parameters& Controls();
    const native_postprocess_source::Parameters& Controls()const;
    bool Needed()const;
    // Caller selects rt_Color as FinalTarget, renders flares there, then passes
    // that target's SRV here. The source normal complex pass writes base RT/ZB.
    void Render(ID3D11ShaderResourceView* scene,ID3D11RenderTargetView* output,ID3D11DepthStencilView* base_depth);
    NativeWorldPostProcessDX11& GPU();
private:
    struct Impl;Impl* impl_;
    NativeWorldPostProcessPass(const NativeWorldPostProcessPass&)=delete;
    NativeWorldPostProcessPass& operator=(const NativeWorldPostProcessPass&)=delete;
};
