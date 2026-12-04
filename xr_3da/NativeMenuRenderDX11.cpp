#include "stdafx.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeMenuRenderDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeRenderResourcesDX11.h"
#include "RenderBackendStatistics.h"
#include "IGame_Persistent.h"
#include <d3d11.h>
#include <d3dcompiler.h>

RenderBackendStatistics& NativeStatisticsDX11();

namespace
{
template<class T> void MenuRelease(T*& p) { if(p){p->Release();p=0;} }
HRESULT MenuCompile(const char* entry,const char* target,ID3DBlob** bytecode)
{
    const char* source=entry[0]=='V'?"#include \"menu.vs\"\n":"#include \"menu.ps\"\n";
    std::string error;
    const HRESULT hr=NativeCompileShaderDX11(source,"menu","SoC native menu",nullptr,
        entry,target,D3DCOMPILE_ENABLE_STRICTNESS,bytecode,error);
    if(FAILED(hr))Msg("! R4 menu shader: %s",error.c_str());
    return hr;
}

// Source positions/UVs and quad index ordering are retained. The vertex shader
// converts D3D9 pixel centers to DX11 centers; no layout/texture-UV shift is added.
void MenuQuad(UIVertex (&v)[4],u32 width,u32 height)
{
    const float w=float(width),h=float(height);
    const float x0=.5f/w,y0=.5f/h,x1=(w+.5f)/w,y1=(h+.5f)/h;
    const u32 color=0xffffffff;
    v[0].set(EPS,h+EPS,EPS_S,1.f,color,x0,y1);
    v[1].set(EPS,EPS,EPS_S,1.f,color,x0,y0);
    v[2].set(w+EPS,h+EPS,EPS_S,1.f,color,x1,y1);
    v[3].set(w+EPS,EPS,EPS_S,1.f,color,x1,y0);
}
}

struct NativeMenuRenderDX11::Impl
{
    NativeDeviceDX11* device=0;
    ID3D11Texture2D* images[2]={0,0};
    ID3D11RenderTargetView* targets[2]={0,0};
    ID3D11ShaderResourceView* views[2]={0,0};
    ID3D11VertexShader* vs=0;
    ID3D11PixelShader* ps=0;
    ID3D11InputLayout* layout=0;
    ID3D11Buffer* vertices=0;
    ID3D11Buffer* indices=0;
    ID3D11Buffer* constants=0;
    ID3D11SamplerState* sampler=0;
    ID3D11BlendState* blend=0;
    ID3D11DepthStencilState* depth=0;
    ID3D11RasterizerState* raster=0;
    u32 width=0,height=0;
    std::uint64_t device_generation=0,target_generation=0;

    void ReleaseTargets()
    {
        if(device){const NativeDeviceDX11::View v=device->BorrowedView();if(v.context){
            ID3D11ShaderResourceView* none[2]={0,0};v.context->PSSetShaderResources(0,2,none);
            v.context->OMSetRenderTargets(0,0,0);
        }}
        for(unsigned i=0;i<2;++i){MenuRelease(views[i]);MenuRelease(targets[i]);MenuRelease(images[i]);}
        width=height=0;target_generation=0;
    }
    void ReleasePrograms()
    {
        MenuRelease(raster);MenuRelease(depth);MenuRelease(blend);MenuRelease(sampler);
        MenuRelease(constants);MenuRelease(indices);MenuRelease(vertices);
        MenuRelease(layout);MenuRelease(ps);MenuRelease(vs);device_generation=0;
    }
    HRESULT Programs()
    {
        const NativeDeviceDX11::View v=device->BorrowedView();if(!v.device)return E_UNEXPECTED;
        ID3DBlob* code=0;HRESULT hr=MenuCompile("VS","vs_4_0",&code);
        if(SUCCEEDED(hr))hr=v.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),0,&vs);
        D3D11_INPUT_ELEMENT_DESC elements[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0}};
        if(SUCCEEDED(hr))hr=v.device->CreateInputLayout(elements,3,code->GetBufferPointer(),code->GetBufferSize(),&layout);
        MenuRelease(code);if(FAILED(hr))return hr;
        hr=MenuCompile("PS","ps_4_0",&code);
        if(SUCCEEDED(hr))hr=v.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),0,&ps);
        MenuRelease(code);if(FAILED(hr))return hr;
        D3D11_BUFFER_DESC bd={};bd.ByteWidth=4*sizeof(UIVertex);bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        hr=v.device->CreateBuffer(&bd,0,&vertices);if(FAILED(hr))return hr;
        const u16 quad[6]={0,1,2,3,2,1};D3D11_SUBRESOURCE_DATA data={};data.pSysMem=quad;
        bd.ByteWidth=sizeof(quad);bd.Usage=D3D11_USAGE_IMMUTABLE;bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
        hr=v.device->CreateBuffer(&bd,&data,&indices);if(FAILED(hr))return hr;
        bd.ByteWidth=16;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        hr=v.device->CreateBuffer(&bd,0,&constants);if(FAILED(hr))return hr;
        D3D11_SAMPLER_DESC sd={};sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxLOD=D3D11_FLOAT32_MAX;
        hr=v.device->CreateSamplerState(&sd,&sampler);if(FAILED(hr))return hr;
        D3D11_BLEND_DESC bs={};bs.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        hr=v.device->CreateBlendState(&bs,&blend);if(FAILED(hr))return hr;
        D3D11_DEPTH_STENCIL_DESC ds={};ds.DepthEnable=FALSE;ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;ds.DepthFunc=D3D11_COMPARISON_ALWAYS;
        hr=v.device->CreateDepthStencilState(&ds,&depth);if(FAILED(hr))return hr;
        D3D11_RASTERIZER_DESC rs={};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_BACK;rs.FrontCounterClockwise=FALSE;rs.DepthClipEnable=TRUE;
        hr=v.device->CreateRasterizerState(&rs,&raster);if(SUCCEEDED(hr))device_generation=v.device_generation;return hr;
    }
    HRESULT Targets()
    {
        const NativeDeviceDX11::View v=device->BorrowedView();
        if(!v.device||!v.width||!v.height||device_generation!=v.device_generation)return E_UNEXPECTED;
        D3D11_TEXTURE2D_DESC td={};td.Width=v.width;td.Height=v.height;td.MipLevels=td.ArraySize=1;
        td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;td.SampleDesc.Count=1;td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        for(unsigned i=0;i<2;++i){HRESULT hr=v.device->CreateTexture2D(&td,0,&images[i]);
            if(SUCCEEDED(hr))hr=v.device->CreateRenderTargetView(images[i],0,&targets[i]);
            if(SUCCEEDED(hr))hr=v.device->CreateShaderResourceView(images[i],0,&views[i]);
            if(FAILED(hr))return hr;}
        UIVertex quad[4];MenuQuad(quad,v.width,v.height);v.context->UpdateSubresource(vertices,0,0,quad,0,0);
        const float screen[4]={2.f/float(v.width),2.f/float(v.height),0,0};v.context->UpdateSubresource(constants,0,0,screen,0,0);
        width=v.width;height=v.height;target_generation=v.target_generation;return S_OK;
    }
};

NativeMenuRenderDX11::NativeMenuRenderDX11():implementation(new Impl){}
NativeMenuRenderDX11::~NativeMenuRenderDX11(){Destroy();delete implementation;}
HRESULT NativeMenuRenderDX11::Initialize(NativeDeviceDX11& device)
{
    Destroy();implementation->device=&device;HRESULT hr=implementation->Programs();
    if(SUCCEEDED(hr))hr=implementation->Targets();if(FAILED(hr))Destroy();return hr;
}
void NativeMenuRenderDX11::ResetBegin(){implementation->ReleaseTargets();NativeResourcesDX11().InvalidateBindings();}
HRESULT NativeMenuRenderDX11::ResetEnd()
{
    if(!implementation->device)return E_UNEXPECTED;
    const HRESULT hr=implementation->Targets();if(FAILED(hr))implementation->ReleaseTargets();return hr;
}
void NativeMenuRenderDX11::Destroy()
{
    implementation->ReleaseTargets();implementation->ReleasePrograms();implementation->device=0;
}
HRESULT NativeMenuRenderDX11::MenuRender()
{
    Impl& m=*implementation;if(!m.device||!g_pGamePersistent)return E_UNEXPECTED;
    const NativeDeviceDX11::View v=m.device->BorrowedView();
    if(!v.context||m.target_generation!=v.target_generation||m.device_generation!=v.device_generation||!m.targets[0])return E_UNEXPECTED;
    NativeResourcesDX11().SetCullMode(NativeCullCounterClockwise);
    ID3D11ShaderResourceView* none[2]={0,0};v.context->PSSetShaderResources(0,2,none);
    D3D11_VIEWPORT viewport={0,0,float(m.width),float(m.height),0,1};v.context->RSSetViewports(1,&viewport);
    v.context->OMSetRenderTargets(1,&m.targets[0],v.depth);NativeResourcesDX11().InvalidateBindings();
    g_pGamePersistent->OnRenderPPUI_main();
    v.context->PSSetShaderResources(0,2,none);v.context->OMSetRenderTargets(1,&m.targets[1],v.depth);
    const float mask[4]={127.f/255.f,127.f/255.f,0,127.f/255.f};v.context->ClearRenderTargetView(m.targets[1],mask);
    NativeResourcesDX11().InvalidateBindings();g_pGamePersistent->OnRenderPPUI_PP();
    v.context->OMSetRenderTargets(1,&v.color,v.depth);v.context->RSSetViewports(1,&viewport);
    v.context->RSSetState(m.raster);v.context->OMSetDepthStencilState(m.depth,0);v.context->OMSetBlendState(m.blend,0,0xffffffff);
    const UINT stride=sizeof(UIVertex),offset=0;v.context->IASetInputLayout(m.layout);v.context->IASetVertexBuffers(0,1,&m.vertices,&stride,&offset);
    v.context->IASetIndexBuffer(m.indices,DXGI_FORMAT_R16_UINT,0);v.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    v.context->VSSetShader(m.vs,0,0);v.context->PSSetShader(m.ps,0,0);v.context->GSSetShader(0,0,0);
    v.context->VSSetConstantBuffers(0,1,&m.constants);v.context->PSSetSamplers(0,1,&m.sampler);v.context->PSSetShaderResources(0,2,m.views);
    v.context->DrawIndexed(6,0,0);v.context->PSSetShaderResources(0,2,none);NativeResourcesDX11().InvalidateBindings();
    RenderBackendStatistics& stat=NativeStatisticsDX11();stat.polys+=2;stat.verts+=4;++stat.calls;++stat.vs;++stat.ps;stat.target_rt+=3;
    return S_OK;
}
