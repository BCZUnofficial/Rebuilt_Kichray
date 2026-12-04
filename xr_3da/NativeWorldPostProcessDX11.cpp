#include "NativeCPUAllocation.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeWorldPostProcessDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeWorldGeometryDX11.h"
#include "NativeWorldVertexStreamDX11.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <vector>
#include <cstring>
#include <cstdio>

namespace
{
template<class T>void Release(T*& p){if(p){p->Release();p=nullptr;}}
struct DepthEntry{D3D11_DEPTH_STENCIL_DESC desc;ID3D11DepthStencilState* state;};
struct Constants{float raster[4],brightness[4];};
}
struct NativeWorldPostProcessDX11::Impl
{
    NativeDeviceDX11& owner;NativeWorldGeometryDX11& geometry;NativeWorldVertexStreamDX11& ring;
    NativeDeviceDX11::View device;
    ID3D11VertexShader* vs=nullptr;ID3D11PixelShader* ps=nullptr;ID3D11InputLayout* layout=nullptr;
    ID3D11Buffer* indices=nullptr;ID3D11Buffer* constants=nullptr;
    ID3D11SamplerState* samplers[2]={};ID3D11BlendState* blend[16]={};
    std::vector<DepthEntry> depth_states;
    float mip_bias=0;bool initialized=false;Statistics statistics;char diagnostic[2048]={};
    Impl(NativeDeviceDX11& d,NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& r):owner(d),geometry(g),ring(r){}
    HRESULT Fail(HRESULT hr,const char* message){std::snprintf(diagnostic,sizeof(diagnostic),"%s (0x%08x)",message,unsigned(hr));return hr;}
    HRESULT Compile(bool vertex,ID3DBlob** code)
    {
        ++statistics.shader_compiles;std::string error;
        const char* source=vertex?"#include \"postprocess.vs\"\n":"#include \"postprocess.ps\"\n";
        HRESULT hr=NativeCompileShaderDX11(source,"postprocess","Native SoC postprocess",nullptr,
            vertex?"VS":"PS",vertex?"vs_5_0":"ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,code,error);
        if(FAILED(hr))std::snprintf(diagnostic,sizeof(diagnostic),"postprocess shader: %s",error.c_str());
        return hr;
    }
    HRESULT Samplers(float bias)
    {
        if(samplers[0]&&mip_bias==bias)return S_OK;
        ID3D11SamplerState* replacement[2]={};HRESULT hr=S_OK;
        for(unsigned i=0;i<2&&SUCCEEDED(hr);++i)
        {
            D3D11_SAMPLER_DESC d={};d.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            d.AddressU=d.AddressV=d.AddressW=i?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
            d.MipLODBias=bias;d.MaxAnisotropy=1;d.ComparisonFunc=D3D11_COMPARISON_ALWAYS;
            d.MinLOD=d.MaxLOD=0; // Source f_linear: D3DTEXF_NONE mip filtering.
            hr=device.device->CreateSamplerState(&d,&replacement[i]);
        }
        if(FAILED(hr)){Release(replacement[0]);Release(replacement[1]);return Fail(hr,"create postprocess samplers");}
        for(unsigned i=0;i<2;++i){Release(samplers[i]);samplers[i]=replacement[i];}mip_bias=bias;return S_OK;
    }
    HRESULT SourceStates()
    {
        // The source state block does not write stencil/color mask or raster
        // state. Preserve these across s_postprocess instead of assuming them.
        ID3D11BlendState* old_blend=nullptr;float factor[4];UINT mask=0;
        device.context->OMGetBlendState(&old_blend,factor,&mask);
        D3D11_BLEND_DESC bd={};bd.RenderTarget[0].RenderTargetWriteMask=15;
        if(old_blend)old_blend->GetDesc(&bd);Release(old_blend);
        unsigned color_mask=bd.RenderTarget[0].RenderTargetWriteMask&15;
        if(!blend[color_mask])
        {
            D3D11_BLEND_DESC d={};auto& r=d.RenderTarget[0];r.BlendEnable=FALSE;
            r.SrcBlend=r.SrcBlendAlpha=D3D11_BLEND_ONE;r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_ZERO;
            r.BlendOp=r.BlendOpAlpha=D3D11_BLEND_OP_ADD;r.RenderTargetWriteMask=BYTE(color_mask);
            HRESULT hr=device.device->CreateBlendState(&d,&blend[color_mask]);if(FAILED(hr))return Fail(hr,"create postprocess blend state");
        }
        ID3D11DepthStencilState* old_depth=nullptr;UINT reference=0;
        device.context->OMGetDepthStencilState(&old_depth,&reference);
        D3D11_DEPTH_STENCIL_DESC dd={};dd.DepthEnable=TRUE;dd.DepthFunc=D3D11_COMPARISON_LESS;
        dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;dd.StencilReadMask=dd.StencilWriteMask=255;
        dd.FrontFace.StencilFunc=dd.BackFace.StencilFunc=D3D11_COMPARISON_ALWAYS;
        dd.FrontFace.StencilFailOp=dd.FrontFace.StencilDepthFailOp=dd.FrontFace.StencilPassOp=D3D11_STENCIL_OP_KEEP;
        dd.BackFace=dd.FrontFace;
        if(old_depth)old_depth->GetDesc(&dd);Release(old_depth);
        dd.DepthFunc=D3D11_COMPARISON_ALWAYS;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        ID3D11DepthStencilState* state=nullptr;
        for(const auto& entry:depth_states)if(!std::memcmp(&dd,&entry.desc,sizeof(dd))){state=entry.state;break;}
        if(!state)
        {
            HRESULT hr=device.device->CreateDepthStencilState(&dd,&state);if(FAILED(hr))return Fail(hr,"create postprocess depth state");
            try{depth_states.push_back({dd,state});}catch(...){Release(state);return Fail(E_OUTOFMEMORY,"cache postprocess depth state");}
        }
        device.context->OMSetBlendState(blend[color_mask],factor,mask);
        device.context->OMSetDepthStencilState(state,reference);return S_OK;
    }
};
NativeWorldPostProcessDX11::NativeWorldPostProcessDX11(NativeDeviceDX11& d,NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& r):impl_(new Impl(d,g,r)){}
NativeWorldPostProcessDX11::~NativeWorldPostProcessDX11(){Destroy();delete impl_;}
HRESULT NativeWorldPostProcessDX11::Initialize()
{
    auto& p=*impl_;if(p.initialized)return p.Fail(E_UNEXPECTED,"postprocess already initialized");
    p.device=p.owner.BorrowedView();if(!p.device.device||!p.device.context)return p.Fail(E_UNEXPECTED,"postprocess device unavailable");
    HRESULT hr=S_OK;ID3DBlob* code=nullptr;
    hr=p.Compile(true,&code);
    if(SUCCEEDED(hr))hr=p.device.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&p.vs);
    const D3D11_INPUT_ELEMENT_DESC elements[]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",1,DXGI_FORMAT_R8G8B8A8_UNORM,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,32,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0}};
    if(SUCCEEDED(hr))hr=p.device.device->CreateInputLayout(elements,6,code->GetBufferPointer(),code->GetBufferSize(),&p.layout);Release(code);
    if(SUCCEEDED(hr))hr=p.Compile(false,&code);
    if(SUCCEEDED(hr))hr=p.device.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&p.ps);Release(code);
    D3D11_BUFFER_DESC desc={};desc.ByteWidth=32;desc.Usage=D3D11_USAGE_DYNAMIC;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    if(SUCCEEDED(hr))hr=p.device.device->CreateBuffer(&desc,nullptr,&p.constants);
    const std::uint16_t quad[]={0,1,2,3,2,1};D3D11_SUBRESOURCE_DATA data={quad,0,0};
    desc.ByteWidth=sizeof(quad);desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_INDEX_BUFFER;desc.CPUAccessFlags=0;
    if(SUCCEEDED(hr))hr=p.device.device->CreateBuffer(&desc,&data,&p.indices);
    if(SUCCEEDED(hr))hr=p.Samplers(0);
    if(FAILED(hr)){Destroy();return p.Fail(hr,"initialize postprocess GPU resources");}
    p.initialized=true;return S_OK;
}
HRESULT NativeWorldPostProcessDX11::Render(const native_postprocess_source::Packed& packed,const Inputs& input)
{
    auto& p=*impl_;const auto current=p.owner.BorrowedView();
    if(!p.initialized||!current.device||current.device_generation!=p.device.device_generation||current.device!=p.device.device)
        return p.Fail(E_UNEXPECTED,"postprocess device generation changed");
    if(!input.scene||!input.noise||!input.output||!input.width||!input.height)return p.Fail(E_INVALIDARG,"postprocess missing source input/target");
    p.geometry.InvalidateBindings(); // Also covers a later state/map failure.
    HRESULT hr=p.Samplers(input.mip_bias);if(FAILED(hr))return hr;
    hr=p.SourceStates();if(FAILED(hr))return hr;
    void* mapped=nullptr;std::uint32_t base=0;
    hr=p.ring.Lock(4,sizeof(native_postprocess_source::Vertex),base,mapped);if(FAILED(hr))return p.Fail(hr,"lock postprocess world ring");
    std::memcpy(mapped,packed.vertices,sizeof(packed.vertices));
    hr=p.ring.Unlock(4,sizeof(native_postprocess_source::Vertex));if(FAILED(hr))return p.Fail(hr,"unlock postprocess world ring");
    auto* buffer=p.ring.BorrowedBuffer();ID3D11Buffer* vb=buffer?p.geometry.BorrowedVertexBuffer(*buffer):nullptr;
    if(!vb)return p.Fail(E_UNEXPECTED,"postprocess world ring unavailable");
    Constants c={{2.f/input.width,2.f/input.height,0,0},{}};std::memcpy(c.brightness,packed.brightness,sizeof(c.brightness));
    D3D11_MAPPED_SUBRESOURCE cb={};hr=p.device.context->Map(p.constants,0,D3D11_MAP_WRITE_DISCARD,0,&cb);
    if(FAILED(hr))return p.Fail(hr,"map postprocess constants");
    std::memcpy(cb.pData,&c,sizeof(c));p.device.context->Unmap(p.constants,0);++p.statistics.constant_uploads;
    auto* ctx=p.device.context;
    // Detach the old rt_Color RTV before binding the same texture as input.
    ctx->OMSetRenderTargets(1,&input.output,input.depth);
    D3D11_VIEWPORT viewport={0,0,float(input.width),float(input.height),0,1};ctx->RSSetViewports(1,&viewport);
    UINT stride=sizeof(native_postprocess_source::Vertex),offset=base*stride;
    ctx->IASetInputLayout(p.layout);ctx->IASetVertexBuffers(0,1,&vb,&stride,&offset);ctx->IASetIndexBuffer(p.indices,DXGI_FORMAT_R16_UINT,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(p.vs,nullptr,0);ctx->PSSetShader(p.ps,nullptr,0);
    ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);
    ctx->VSSetConstantBuffers(0,1,&p.constants);ctx->PSSetConstantBuffers(0,1,&p.constants);
    ctx->PSSetSamplers(0,2,p.samplers);ID3D11ShaderResourceView* views[]={input.scene,input.scene,input.noise};ctx->PSSetShaderResources(0,3,views);
    ctx->DrawIndexed(6,0,0);++p.statistics.draws;
    ID3D11ShaderResourceView* empty[3]={};ctx->PSSetShaderResources(0,3,empty);
    p.geometry.InvalidateBindings();return S_OK;
}
void NativeWorldPostProcessDX11::Destroy()
{
    if(!impl_)return;auto& p=*impl_;
    Release(p.vs);Release(p.ps);Release(p.layout);Release(p.indices);Release(p.constants);
    for(auto*& s:p.samplers)Release(s);for(auto*& b:p.blend)Release(b);
    for(auto& d:p.depth_states)Release(d.state);p.depth_states.clear();p.initialized=false;p.device={};
}
NativeWorldPostProcessDX11::Statistics NativeWorldPostProcessDX11::ReadStatistics()const{return impl_->statistics;}
const char* NativeWorldPostProcessDX11::LastDiagnostic()const{return impl_->diagnostic;}
