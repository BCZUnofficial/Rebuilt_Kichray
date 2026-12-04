#include "NativeCPUAllocation.h"
#include "NativeWorldSunShaftsDX11.h"
#include "NativeSunShaftsMath.h"
#include "NativeDeviceDX11.h"
#include "NativeShaderCompilerDX11.h"
#include <d3d11.h>
#include <algorithm>
#include <cstring>
#include <string>

namespace
{
template<class T> void Release(T*& value){if(value)value->Release();value=nullptr;}
struct Constants
{
    float shadow[16],color[4],ray[4],dimensions[4],limits[4];
};
static_assert(sizeof(Constants)==128,"sun shafts constant-buffer layout");

// The next consumer is ordinary PP UI. Restore its output/depth/blend/raster
// state; the integration invalidates shader/resource caches after our draws.
struct OutputState
{
    ID3D11DeviceContext* context;
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]={};
    ID3D11DepthStencilView* depth=nullptr;
    ID3D11DepthStencilState* depth_state=nullptr;
    ID3D11BlendState* blend=nullptr;ID3D11RasterizerState* raster=nullptr;
    FLOAT factors[4]={};UINT mask=~0u,reference=0,count=D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]={};
    explicit OutputState(ID3D11DeviceContext* c):context(c)
    {
        context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,&depth);
        context->OMGetDepthStencilState(&depth_state,&reference);
        context->OMGetBlendState(&blend,factors,&mask);context->RSGetState(&raster);
        context->RSGetViewports(&count,viewports);
    }
    ~OutputState()
    {
        context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,targets,depth);
        context->OMSetDepthStencilState(depth_state,reference);
        context->OMSetBlendState(blend,factors,mask);context->RSSetState(raster);
        context->RSSetViewports(count,viewports);
        for(auto*& target:targets)Release(target);Release(depth);Release(depth_state);Release(blend);Release(raster);
    }
};
}

struct NativeWorldSunShaftsDX11::Impl
{
    NativeDeviceDX11& owner;NativeDeviceDX11::View device;
    ID3D11VertexShader* vertex=nullptr;ID3D11PixelShader* march[2]={},*composite=nullptr;
    ID3D11Buffer* constants=nullptr;ID3D11SamplerState* compare=nullptr,*point=nullptr;
    ID3D11DepthStencilState* no_depth=nullptr;ID3D11RasterizerState* raster=nullptr;
    ID3D11BlendState* opaque=nullptr,*add=nullptr;
    ID3D11Texture2D* image=nullptr;ID3D11RenderTargetView* target=nullptr;ID3D11ShaderResourceView* view=nullptr;
    UINT width=0,height=0;std::uint64_t generation=0;bool initialized=false,valid=false;
    Frame frame;Constants data={};Statistics stats;std::string error;
    explicit Impl(NativeDeviceDX11& d):owner(d){}
    ~Impl(){Destroy();}
    HRESULT Fail(HRESULT hr,const char* message){error=message;return hr;}
    HRESULT CheckDevice()
    {
        device=owner.BorrowedView();
        if(!device.device||!device.context)return Fail(E_UNEXPECTED,"Sun shafts require a live native device");
        if(generation&&generation!=device.device_generation)return Fail(DXGI_ERROR_DEVICE_REMOVED,"Sun shafts owner survived device replacement");
        return S_OK;
    }
    void Unbind()
    {
        if(!device.context)return;
        ID3D11ShaderResourceView* none[16]={};device.context->PSSetShaderResources(0,16,none);
        device.context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    void ReleaseVolume()
    {
        valid=false;
        if(image){device=owner.BorrowedView();Unbind();}
        Release(view);Release(target);Release(image);width=height=0;
    }
    void ReleaseTargets(){ReleaseVolume();}
    void Destroy()
    {
        ReleaseTargets();Release(vertex);for(auto*& shader:march)Release(shader);Release(composite);
        Release(constants);Release(compare);Release(point);Release(no_depth);Release(raster);Release(opaque);Release(add);
        initialized=false;generation=0;
    }
    HRESULT Compile(const char* name,const char* stage,int hardware,ID3DBlob** code)
    {
        const std::string samples=std::to_string(native_sun_shafts::RaySamples);
        const D3D_SHADER_MACRO macros[]={{"SUN_SHAFTS_RAY_SAMPLES",samples.c_str()},{"SUN_SHAFTS_HARDWARE",hardware?"1":"0"},{nullptr,nullptr}};
        ++stats.shader_compiles;
        return NativeCompileShaderDX11(std::string("#include \"sunshafts/")+name+"\"\n","lighting",name,
            macros,"main",stage,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_PACK_MATRIX_ROW_MAJOR,code,error);
    }
    HRESULT Initialize()
    {
        if(initialized)return S_OK;HRESULT hr=CheckDevice();if(FAILED(hr))return hr;
        generation=device.device_generation;ID3DBlob* code=nullptr;
        hr=Compile("fullscreen.vs","vs_5_0",1,&code);
        if(SUCCEEDED(hr))hr=device.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vertex);Release(code);
        for(unsigned variant=0;variant<2&&SUCCEEDED(hr);++variant)
        {
            hr=Compile("raymarch.ps","ps_5_0",variant==0,&code);
            if(SUCCEEDED(hr))hr=device.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&march[variant]);Release(code);
        }
        if(SUCCEEDED(hr))hr=Compile("composite.ps","ps_5_0",1,&code);
        if(SUCCEEDED(hr))hr=device.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&composite);Release(code);
        D3D11_BUFFER_DESC bd={};bd.ByteWidth=sizeof(Constants);bd.Usage=D3D11_USAGE_DYNAMIC;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(SUCCEEDED(hr))hr=device.device->CreateBuffer(&bd,nullptr,&constants);
        D3D11_SAMPLER_DESC sd={};sd.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;sd.MaxLOD=0;sd.MaxAnisotropy=1;
        if(SUCCEEDED(hr))hr=device.device->CreateSamplerState(&sd,&compare);
        sd.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;sd.ComparisonFunc=D3D11_COMPARISON_ALWAYS;
        if(SUCCEEDED(hr))hr=device.device->CreateSamplerState(&sd,&point);
        D3D11_DEPTH_STENCIL_DESC dd={};dd.DepthEnable=FALSE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dd.DepthFunc=D3D11_COMPARISON_ALWAYS;
        if(SUCCEEDED(hr))hr=device.device->CreateDepthStencilState(&dd,&no_depth);
        D3D11_RASTERIZER_DESC rd={};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
        if(SUCCEEDED(hr))hr=device.device->CreateRasterizerState(&rd,&raster);
        D3D11_BLEND_DESC blend={};blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        if(SUCCEEDED(hr))hr=device.device->CreateBlendState(&blend,&opaque);
        auto& b=blend.RenderTarget[0];b.BlendEnable=TRUE;b.SrcBlend=D3D11_BLEND_ONE;b.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;b.BlendOp=D3D11_BLEND_OP_ADD;
        b.SrcBlendAlpha=D3D11_BLEND_ZERO;b.DestBlendAlpha=D3D11_BLEND_ONE;b.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        if(SUCCEEDED(hr))hr=device.device->CreateBlendState(&blend,&add);
        if(FAILED(hr)){if(error.empty())error="Sun shafts pipeline creation failed";Destroy();return hr;}
        initialized=true;return S_OK;
    }
    HRESULT Resize(UINT w,UINT h)
    {
        if(width==w&&height==h)return S_OK;ReleaseVolume();
        D3D11_TEXTURE2D_DESC desc={};desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=1;desc.SampleDesc.Count=1;
        // The sunlight hue is uniform for the frame. Store the two independent
        // integrals at full precision and apply RGB in the composite pass.
        desc.Format=DXGI_FORMAT_R32G32_FLOAT;desc.Usage=D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr=device.device->CreateTexture2D(&desc,nullptr,&image);
        if(SUCCEEDED(hr))hr=device.device->CreateRenderTargetView(image,nullptr,&target);
        if(SUCCEEDED(hr))hr=device.device->CreateShaderResourceView(image,nullptr,&view);
        if(FAILED(hr)){ReleaseVolume();return Fail(hr,"Sun shafts full-resolution target allocation failed");}
        width=w;height=h;++stats.target_creates;return S_OK;
    }
    void State(UINT w,UINT h,ID3D11PixelShader* shader,ID3D11BlendState* blend)
    {
        auto* ctx=device.context;D3D11_VIEWPORT viewport={0,0,float(w),float(h),0,1};ctx->RSSetViewports(1,&viewport);ctx->RSSetState(raster);
        ctx->OMSetDepthStencilState(no_depth,0);ctx->OMSetBlendState(blend,nullptr,~0u);
        ctx->IASetInputLayout(nullptr);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vertex,nullptr,0);ctx->PSSetShader(shader,nullptr,0);ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);
        ctx->PSSetConstantBuffers(0,1,&constants);
    }
};

NativeWorldSunShaftsDX11::NativeWorldSunShaftsDX11(NativeDeviceDX11& d):impl_(new Impl(d)){}
NativeWorldSunShaftsDX11::~NativeWorldSunShaftsDX11(){delete impl_;}
HRESULT NativeWorldSunShaftsDX11::Render(const Frame& frame,ID3D11ShaderResourceView* position,
    ID3D11ShaderResourceView* depth,ID3D11ShaderResourceView* shadow,
    ID3D11ShaderResourceView* jitter0,ID3D11SamplerState* jitter_sampler)
{
    auto& p=*impl_;p.valid=false;
    if(frame.intensity<=0||(frame.sun_color[0]==0&&frame.sun_color[1]==0&&frame.sun_color[2]==0))return S_FALSE;
    using namespace native_sun_shafts;
    if(!frame.width||!frame.height||!frame.shadow_size||!position||!depth||!shadow||!jitter0||!jitter_sampler||!FiniteRange(frame.shadow,16)||
       !FiniteRange(frame.inverse_projection,2)||!FiniteRange(frame.sun_color,3)||!Finite(frame.intensity)||!Finite(frame.ray_far)||
       frame.intensity>2||frame.ray_far<=NearDepth||frame.ray_far>MaxDistance||frame.inverse_projection[0]<=0||frame.inverse_projection[1]<=0)
        return p.Fail(E_INVALIDARG,"Invalid prepared sun shafts frame or borrowed inputs");
    HRESULT hr=p.CheckDevice();if(FAILED(hr))return hr;
    ID3D11Resource* resource=nullptr;ID3D11Texture2D* source=nullptr;shadow->GetResource(&resource);
    hr=resource->QueryInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&source));Release(resource);
    if(FAILED(hr))return p.Fail(E_INVALIDARG,"Sun shafts source must be a 2D map");
    D3D11_TEXTURE2D_DESC desc={};source->GetDesc(&desc);D3D11_SHADER_RESOURCE_VIEW_DESC srv={};shadow->GetDesc(&srv);
    ID3D11Device* source_device=nullptr;source->GetDevice(&source_device);const bool same_device=source_device==p.device.device;Release(source_device);
    const DXGI_FORMAT texture_format=frame.hardware_shadow?DXGI_FORMAT_R24G8_TYPELESS:DXGI_FORMAT_R32_FLOAT;
    const DXGI_FORMAT view_format=frame.hardware_shadow?DXGI_FORMAT_R24_UNORM_X8_TYPELESS:DXGI_FORMAT_R32_FLOAT;
    if(!same_device||desc.Width!=frame.shadow_size||desc.Height!=frame.shadow_size||desc.MipLevels!=1||desc.ArraySize!=1||
       desc.SampleDesc.Count!=1||desc.Format!=texture_format||srv.Format!=view_format||srv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D||
       srv.Texture2D.MostDetailedMip!=0||srv.Texture2D.MipLevels!=1)
    {Release(source);return p.Fail(E_INVALIDARG,"Sun shafts source dimensions or format mismatch");}
    Release(source);
    hr=p.Initialize();if(FAILED(hr))return hr;
    hr=p.Resize(frame.width,frame.height);if(FAILED(hr))return hr;
    p.frame=frame;p.data={};std::copy(frame.shadow,frame.shadow+16,p.data.shadow);
    std::copy(frame.sun_color,frame.sun_color+3,p.data.color);p.data.color[3]=frame.intensity;
    p.data.ray[0]=NearDepth;p.data.ray[1]=frame.ray_far;p.data.ray[2]=frame.inverse_projection[0];p.data.ray[3]=frame.inverse_projection[1];
    p.data.dimensions[0]=float(frame.width);p.data.dimensions[1]=float(frame.height);p.data.dimensions[2]=float(p.width);p.data.dimensions[3]=float(p.height);
    p.data.limits[0]=1.f/frame.shadow_size;p.data.limits[1]=HudDepth;
    D3D11_MAPPED_SUBRESOURCE mapped={};hr=p.device.context->Map(p.constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);if(FAILED(hr))return p.Fail(hr,"Sun shafts constants upload failed");
    std::memcpy(mapped.pData,&p.data,sizeof(p.data));p.device.context->Unmap(p.constants,0);++p.stats.constant_uploads;
    p.Unbind();p.device.context->OMSetRenderTargets(1,&p.target,nullptr);p.State(p.width,p.height,p.march[frame.hardware_shadow?0:1],p.opaque);
    ID3D11ShaderResourceView* resources[]={position,depth,shadow,nullptr,nullptr,jitter0};p.device.context->PSSetShaderResources(0,6,resources);
    ID3D11SamplerState* samplers[]={p.compare,p.point,jitter_sampler};p.device.context->PSSetSamplers(0,3,samplers);
    p.device.context->Draw(3,0);++p.stats.raymarch_draws;p.Unbind();p.valid=true;return S_OK;
}
HRESULT NativeWorldSunShaftsDX11::Composite(std::uint32_t frame,ID3D11ShaderResourceView* depth,ID3D11ShaderResourceView* tonemap,ID3D11RenderTargetView* low)
{
    auto& p=*impl_;if(!p.valid||frame!=p.frame.id)return S_FALSE;
    if(!depth||!tonemap||!low)return p.Fail(E_INVALIDARG,"Sun shafts composite requires real scene and tonemap targets");
    HRESULT hr=p.CheckDevice();if(FAILED(hr))return hr;
    OutputState restore(p.device.context);p.Unbind();p.device.context->OMSetRenderTargets(1,&low,nullptr);
    p.State(p.frame.width,p.frame.height,p.composite,p.add);
    ID3D11ShaderResourceView* resources[]={nullptr,depth,nullptr,p.view,tonemap};p.device.context->PSSetShaderResources(0,5,resources);
    p.device.context->Draw(3,0);++p.stats.composite_draws;p.Unbind();return S_OK;
}
void NativeWorldSunShaftsDX11::ReleaseTargets(){impl_->ReleaseTargets();}
NativeWorldSunShaftsDX11::Statistics NativeWorldSunShaftsDX11::ReadStatistics()const{return impl_->stats;}
const char* NativeWorldSunShaftsDX11::LastDiagnostic()const{return impl_->error.c_str();}
