#include "stdafx.h"
#include "NativeWorldPostProcessPass.h"
#include "NativeWorldScene.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"
#include "xrRender/xrRender_console.h"

namespace
{
int SourceFloor(float value){return iFloor(value);}
int SourceCeil(float value){return iCeil(value);}
int SourceRandom(void*,int bound){return ::Random.randI(bound);}
}
struct NativeWorldPostProcessPass::Impl
{
    NativeWorldScene& scene;NativeRenderResourcesDX11& core;NativeWorldPostProcessDX11 gpu;
    native_postprocess_source::Parameters controls;native_postprocess_source::History history;
    NativeTextureDX11* noise=nullptr;bool created=false;
    Impl(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& c)
        :scene(s),core(c),gpu(d,s.DrawContext().GPU(),s.DrawContext().VertexStream()){}
    void Check(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),gpu.LastDiagnostic());}
    void Invalidate(){core.InvalidateBindings();scene.DrawContext().GPU().InvalidateBindings();}
};
NativeWorldPostProcessPass::NativeWorldPostProcessPass(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& c):impl_(new Impl(s,d,c)){}
NativeWorldPostProcessPass::~NativeWorldPostProcessPass(){Destroy();delete impl_;}
void NativeWorldPostProcessPass::Create()
{
    auto& p=*impl_;R_ASSERT(!p.created);
    // Source reset_end constructs a fresh CRenderTarget, resetting all controls
    // and noise history; its s_postprocess owns this texture at target creation.
    p.controls={};p.history={};p.Check(p.gpu.Initialize());
    p.noise=p.core.AcquireTexture("fx\\fx_noise2");R_ASSERT(p.noise);p.created=true;
}
void NativeWorldPostProcessPass::Destroy()
{
    if(!impl_)return;auto& p=*impl_;p.gpu.Destroy();p.core.ReleaseTexture(p.noise);p.created=false;
}
void NativeWorldPostProcessPass::ResetBegin(){Destroy();}
void NativeWorldPostProcessPass::ResetEnd(){Create();}
native_postprocess_source::Parameters& NativeWorldPostProcessPass::Controls(){return impl_->controls;}
const native_postprocess_source::Parameters& NativeWorldPostProcessPass::Controls()const{return impl_->controls;}
bool NativeWorldPostProcessPass::Needed()const{return native_postprocess_source::Needed(impl_->controls);}
void NativeWorldPostProcessPass::Render(ID3D11ShaderResourceView* scene,ID3D11RenderTargetView* output,ID3D11DepthStencilView* base_depth)
{
    auto& p=*impl_;R_ASSERT(p.created&&p.noise&&scene&&output);
    // Source binds s_postprocess before querying active texture dimensions.
    // Do not substitute DDS header dimensions before the resource is prepared.
    p.core.PrepareTexture(*p.noise,Device.dwTimeContinual);const auto description=p.core.DescribeTexture(*p.noise);
    native_postprocess_source::Frame frame;frame.width=Device.dwWidth;frame.height=Device.dwHeight;
    frame.noise_width=description.width;frame.noise_height=description.height;
    frame.time_delta=Device.fTimeDelta;frame.offset_u=ps_r1_pps_u;frame.offset_v=ps_r1_pps_v;
    const native_postprocess_source::Callbacks callbacks={nullptr,SourceFloor,SourceCeil,SourceRandom};
    native_postprocess_source::Packed packed;
    R_ASSERT2(native_postprocess_source::Pack(p.controls,p.history,frame,callbacks,packed),"Invalid source postprocess input");
    NativeWorldPostProcessDX11::Inputs input;input.scene=scene;input.noise=p.core.TextureView(*p.noise);
    input.output=output;input.depth=base_depth;input.width=frame.width;input.height=frame.height;input.mip_bias=ps_r2_tf_Mipbias;
    const auto before=p.gpu.ReadStatistics();p.Check(p.gpu.Render(packed,input));p.Invalidate();
    const auto after=p.gpu.ReadStatistics();auto& stats=NativeStatisticsDX11();
    stats.calls+=u32(after.draws-before.draws);stats.verts+=u32((after.draws-before.draws)*4);stats.polys+=u32((after.draws-before.draws)*2);
}
NativeWorldPostProcessDX11& NativeWorldPostProcessPass::GPU(){return impl_->gpu;}
