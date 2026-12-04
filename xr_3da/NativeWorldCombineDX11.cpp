#include "NativeCPUAllocation.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeWorldCombineDX11.h"
#include "NativeWorldCombineSource.h"
#include "NativeWorldCombineShadersDX11.h"
#include "NativeLensDropTiles.h"
#include "NativeDeviceDX11.h"
#include "NativeWorldGeometryDX11.h"
#include "NativeWorldVertexStreamDX11.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <cmath>
#include <string>
#include <cstdio>
#include <utility>

namespace
{
template<class T> void Release(T*& p) { if(p){p->Release();p=nullptr;} }
struct Target
{
    ID3D11Texture2D* image=nullptr;
    ID3D11RenderTargetView* target=nullptr;
    ID3D11ShaderResourceView* view=nullptr;
    void Clear() { Release(view);Release(target);Release(image); }
};
struct ComputeTarget
{
    ID3D11ShaderResourceView* view=nullptr;
    ID3D11UnorderedAccessView* output=nullptr;
    void Clear() { Release(view); Release(output); }
};
enum { DeferredPS,BuildPS,Lum64PS,Lum8PS,Lum1PS,FilterPS,FastPS,FinalAA,FinalNAA,FinalAAD,FinalNAAD,ReflectionCapturePS,PixelCount };
using namespace native_combine_source;
}

struct NativeWorldCombineDX11::Impl
{
    NativeDeviceDX11& owner;
    NativeWorldGeometryDX11& geometry;
    NativeWorldVertexStreamDX11& ring;
    Options options;
    NativeDeviceDX11::View device;
    Target generic[2], bloom[2], lum64,lum8,history[4];
    ComputeTarget hbao_depth_slices, hbao_visibility;
    Target hbao_full;
    Target reflection_scene;
    ID3D11VertexShader* hbao_vertex=nullptr;
    ID3D11ComputeShader* hbao_deinterleave=nullptr;
    ID3D11ComputeShader* hbao_evaluate=nullptr;
    ID3D11PixelShader* hbao_filter=nullptr;
    bool hbao_ready=false;
    std::uint32_t hbao_frame=0;
    ID3D11VertexShader* vertex=nullptr;
    ID3D11PixelShader* pixels[PixelCount]={};
    ID3D11InputLayout* layouts[4]={};
    ID3D11Buffer* indices=nullptr,*constants=nullptr,*lens_constants=nullptr;
    bool lens_buffer_has_drops=false;
    unsigned last_vertex_offset=0,last_vertex_stride=0;
    ID3D11SamplerState* samplers[3]={};
    float mip_bias=0;
    ID3D11BlendState* opaque=nullptr;
    ID3D11DepthStencilState* no_depth=nullptr,*stencil_geometry=nullptr,*forward_depth=nullptr;
    ID3D11RasterizerState* raster=nullptr,*back_cull=nullptr;
    std::uint32_t width=0,height=0;
    bool initialized=false,distorted=false;
    // 0 idle, 1 sky, 2 deferred, 3 forward, 4 bloom, 5 distortion, 6 final.
    unsigned phase=0,exposure_pair=0;
    Frame frame;
    Inputs inputs;
    Constants c={};
    float saved_view_projection[16]={};
    float bloom_factor=.5f,luminance_adapt=.5f;
    Statistics statistics;
    char diagnostic[4096]={};
    Impl(NativeDeviceDX11& v,NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& r):owner(v),geometry(g),ring(r) {}
    HRESULT Fail(HRESULT hr,const char* message)
    { std::snprintf(diagnostic,sizeof(diagnostic),"%s (0x%08x)",message,unsigned(hr));return hr; }
    HRESULT Valid()
    {
        const auto current=owner.BorrowedView();
        if(!initialized||!current.device||!current.context)return Fail(E_UNEXPECTED,"combine not initialized");
        if(current.device_generation!=device.device_generation||current.device!=device.device)
            return Fail(E_UNEXPECTED,"combine device changed; Destroy/Initialize required");
        return S_OK;
    }
    void UnbindInputs()
    {
        if(!device.context)return;
        ID3D11ShaderResourceView* empty[13]={};
        device.context->PSSetShaderResources(0,_countof(empty),empty);
        device.context->VSSetShaderResources(0,_countof(empty),empty);
    }
    void Unbind()
    {
        if(!device.context)return;
        UnbindInputs();
        device.context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    HRESULT CreateTarget(Target& t,unsigned w,unsigned h,DXGI_FORMAT format)
    {
        D3D11_TEXTURE2D_DESC desc={};desc.Width=w;desc.Height=h;desc.MipLevels=1;desc.ArraySize=1;
        desc.Format=format;desc.SampleDesc.Count=1;desc.Usage=D3D11_USAGE_DEFAULT;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr=device.device->CreateTexture2D(&desc,nullptr,&t.image);
        if(SUCCEEDED(hr))hr=device.device->CreateRenderTargetView(t.image,nullptr,&t.target);
        if(SUCCEEDED(hr))hr=device.device->CreateShaderResourceView(t.image,nullptr,&t.view);
        return FAILED(hr)?Fail(hr,"create combine target"):S_OK;
    }
    HRESULT CreateComputeTarget(ComputeTarget& target, UINT target_width, UINT target_height, UINT slices, DXGI_FORMAT format)
    {
        D3D11_TEXTURE2D_DESC desc={};
        desc.Width=target_width; desc.Height=target_height; desc.MipLevels=1; desc.ArraySize=slices;
        desc.Format=format; desc.SampleDesc.Count=1; desc.Usage=D3D11_USAGE_DEFAULT;
        desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
        ID3D11Texture2D* image=nullptr;
        HRESULT hr=device.device->CreateTexture2D(&desc,nullptr,&image);
        if (SUCCEEDED(hr)) hr=device.device->CreateUnorderedAccessView(image,nullptr,&target.output);
        if (SUCCEEDED(hr)) hr=device.device->CreateShaderResourceView(image,nullptr,&target.view);
        Release(image);
        return FAILED(hr) ? Fail(hr,"create HBAO compute target") : S_OK;
    }
    HRESULT BindLensDrops(const native_rain::LensDropSprite* drops,const native_rain::LensDropLight* lights,unsigned count)
    {
        if(count>native_rain::LensDropCapacity || (count && (!drops || !lights)))
            return Fail(E_INVALIDARG,"invalid lens drops");
        if(count || lens_buffer_has_drops)
        {
            native_rain::LensDropTiles tiles;
            tiles.Fill(drops,lights,count,width,height);
            D3D11_MAPPED_SUBRESOURCE mapped={};
            const HRESULT hr=device.context->Map(lens_constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
            if(FAILED(hr))return Fail(hr,"map lens constants");
            std::memcpy(mapped.pData,&tiles,sizeof(tiles));
            device.context->Unmap(lens_constants,0);
            lens_buffer_has_drops=count!=0;
        }
        device.context->PSSetConstantBuffers(1,1,&lens_constants);
        return S_OK;
    }
    HRESULT EnsureHbaoShaders()
    {
        if (hbao_filter) return S_OK;
        auto compile = [this](const char* family, const char* path, const char* profile, ID3DBlob** blob)
        {
            const std::string source = std::string("#include \"") + path + "\"\n";
            std::string error;
            ++statistics.shader_compiles;
            const HRESULT hr = NativeCompileShaderDX11(source, family, path, nullptr, "main",
                profile, D3DCOMPILE_ENABLE_STRICTNESS, blob, error);
            return FAILED(hr) ? Fail(hr, error.c_str()) : S_OK;
        };
        ID3DBlob* blob=nullptr;
        HRESULT hr=compile("lighting", "rain/fullscreen.vs", "vs_5_0", &blob);
        if (SUCCEEDED(hr))
            hr=device.device->CreateVertexShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &hbao_vertex);
        Release(blob);
        auto compute = [&](const char* file, ID3D11ComputeShader** cs)
        {
            HRESULT result=compile("combine", file, "cs_5_0", &blob);
            if (SUCCEEDED(result))
                result=device.device->CreateComputeShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, cs);
            Release(blob);
            return result;
        };
        if (SUCCEEDED(hr)) hr=compute("hbao_deinterleave.cs", &hbao_deinterleave);
        if (SUCCEEDED(hr)) hr=compute("hbao_evaluate.cs", &hbao_evaluate);
        if (SUCCEEDED(hr)) hr=compile("combine", "hbao_filter.ps", "ps_5_0", &blob);
        if (SUCCEEDED(hr))
            hr=device.device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &hbao_filter);
        Release(blob);
        if (FAILED(hr))
        {
            Release(hbao_vertex); Release(hbao_deinterleave); Release(hbao_evaluate); Release(hbao_filter);
        }
        return hr;
    }
    HRESULT Compile(unsigned index,bool vs,ID3DBlob** code,bool distort=false,bool reflection_capture=false)
    {
        const char* flags[9]={"USE_BRANCHING","USE_R2_STATIC_SUN","USE_SUPER_SPECULAR","USE_GAMMA_22","USE_MBLUR","FP16_FILTER","USE_VTF","USE_DISTORT","FORCE_GLOSS"};
        bool enabled[9]={true,options.static_sun,options.super_specular,options.gamma_22,options.motion_blur,options.fp16_filter,options.vertex_tonemap,distort,options.force_gloss};
        char gloss[64];std::snprintf(gloss,sizeof(gloss),"%f",options.force_gloss_value);
        D3D_SHADER_MACRO macros[11]={};unsigned n=0;
        for(unsigned i=0;i<9;++i)if(enabled[i])macros[n++]={flags[i],i==8?gloss:"1"};
        if(reflection_capture)macros[n++]={"NATIVE_SSR_CAPTURE","1"};
        const char* file=vs?"screen.vs":native_combine_shaders::pixels[index];
        const std::string source=std::string("#include \"")+file+"\"\n";
        std::string error;
        ++statistics.shader_compiles;
        HRESULT hr=NativeCompileShaderDX11(source,"combine","Native SoC combine",macros,
            vs?"VS":"PS",vs?"vs_5_0":"ps_5_0",D3DCOMPILE_ENABLE_STRICTNESS,code,error);
        if(FAILED(hr))std::snprintf(diagnostic,sizeof(diagnostic),"combine shader %u: %s",index,error.c_str());
        return hr;
    }
    void TargetState(ID3D11RenderTargetView* a,ID3D11RenderTargetView* b,unsigned w,unsigned h,
        ID3D11DepthStencilView* depth,ID3D11DepthStencilState* state,ID3D11BlendState* blend, bool cull=false)
    {
        Unbind();ID3D11RenderTargetView* targets[2]={a,b};
        device.context->OMSetRenderTargets(b?2:1,targets,depth);
        device.context->OMSetDepthStencilState(state,state==stencil_geometry?1:0);
        const float factor[4]={};device.context->OMSetBlendState(blend,factor,0xffffffff);
        device.context->RSSetState(cull?back_cull:raster);
        D3D11_VIEWPORT vp={0,0,float(w),float(h),0,1};device.context->RSSetViewports(1,&vp);
    }
    HRESULT Draw(unsigned pixel,const Vertex (&q)[4],unsigned w,unsigned h,
        ID3D11ShaderResourceView* image=nullptr,ID3D11ShaderResourceView* bloom_input=nullptr,bool reuse_vertices=false)
    {
        const bool scene=pixel==DeferredPS || pixel==ReflectionCapturePS;
        const QuadLayout kind=scene?CombineVP:(pixel>=FinalAA?AA:
            ((pixel==BuildPS||pixel==Lum64PS||pixel==FastPS)?Build:Filter));
        const unsigned source_stride=Stride(kind);
        c.raster=V(2.f/w,2.f/h,pixel==DeferredPS?1.f:0.f,float(kind));
        HRESULT hr=S_OK;
        if(!reuse_vertices)
        {
            void* data=nullptr;unsigned offset=0;
            hr=ring.Lock(4,source_stride,offset,data);if(FAILED(hr))return Fail(hr,"lock shared combine vertices");
            Pack(data,q,kind,float(w),float(h));
            hr=ring.Unlock(4,source_stride);if(FAILED(hr))return Fail(hr,"unlock shared combine vertices");
            last_vertex_offset=offset;last_vertex_stride=source_stride;
        }
        else if(last_vertex_stride!=source_stride)return Fail(E_UNEXPECTED,"combine source vertex reuse layout mismatch");
        auto* source_buffer=ring.BorrowedBuffer();
        ID3D11Buffer* vertices=source_buffer?geometry.BorrowedVertexBuffer(*source_buffer):nullptr;
        if(!vertices)return Fail(E_UNEXPECTED,"combine shared ring unavailable/mapped");
        D3D11_MAPPED_SUBRESOURCE mapped={};
        hr=device.context->Map(constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
        if(FAILED(hr))return Fail(hr,"map combine constants");
        std::memcpy(mapped.pData,&c,sizeof(c));device.context->Unmap(constants,0);++statistics.constant_uploads;
        UINT stride=source_stride,offset=last_vertex_offset*source_stride;
        device.context->IASetInputLayout(layouts[kind]);device.context->IASetVertexBuffers(0,1,&vertices,&stride,&offset);
        device.context->IASetIndexBuffer(indices,DXGI_FORMAT_R16_UINT,0);
        device.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        device.context->VSSetShader(vertex,nullptr,0);device.context->PSSetShader(pixels[pixel],nullptr,0);
        device.context->GSSetShader(nullptr,nullptr,0);device.context->HSSetShader(nullptr,nullptr,0);device.context->DSSetShader(nullptr,nullptr,0);
        device.context->VSSetConstantBuffers(0,1,&constants);device.context->PSSetConstantBuffers(0,1,&constants);
        device.context->VSSetSamplers(0,3,samplers);device.context->PSSetSamplers(0,3,samplers);
        ID3D11ShaderResourceView* views[13]={};
        if(scene)
        {
            views[0]=inputs.position;views[1]=inputs.normal;views[2]=inputs.albedo;views[3]=inputs.accumulator;
            views[4]=history[exposure_pair+1].view;views[5]=inputs.material;
            views[6]=inputs.environment[0];views[7]=inputs.environment[1];
            views[11]=inputs.puddle_layer;
            views[12]=c.material.y > 0.f ? hbao_full.view : nullptr;
            if(pixel==ReflectionCapturePS) views[10]=inputs.opaque_depth;
        }
        if(pixel==Lum1PS)views[4]=history[exposure_pair].view;
        if(pixel>=FinalAA && pixel<=FinalNAAD)
        { views[0]=inputs.position;views[1]=inputs.normal;views[10]=distorted?generic[1].view:nullptr; }
        views[8]=image;views[9]=bloom_input;
        device.context->PSSetShaderResources(0,_countof(views),views);
        ID3D11ShaderResourceView* vertex_tone=pixel==DeferredPS?views[4]:nullptr;
        device.context->VSSetShaderResources(4,1,&vertex_tone);
        device.context->DrawIndexed(6,0,0);++statistics.draws;
        return S_OK;
    }
};

NativeWorldCombineDX11::NativeWorldCombineDX11(NativeDeviceDX11& d,NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& r):impl_(new Impl(d,g,r)) {}
NativeWorldCombineDX11::~NativeWorldCombineDX11() { Destroy();delete impl_; }

HRESULT NativeWorldCombineDX11::Initialize(const Options& o)
{
    Destroy();Impl& p=*impl_;p.options=o;p.device=p.owner.BorrowedView();
    if(!p.device.device||!p.device.context)return p.Fail(E_UNEXPECTED,"combine needs native device");
    HRESULT hr=S_OK;ID3DBlob* code=nullptr;
    try
    {
        hr=p.Compile(0,true,&code);
        if(SUCCEEDED(hr))hr=p.device.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&p.vertex);
        for(unsigned kind=0;kind<4&&SUCCEEDED(hr);++kind)
        {
            D3D11_INPUT_ELEMENT_DESC elements[9]={};
            elements[0]={"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
            for(unsigned t=0;t<8;++t)
            {
                DXGI_FORMAT format=DXGI_FORMAT_R32G32B32A32_FLOAT;unsigned offset=0;
                if(kind==Build){format=DXGI_FORMAT_R32G32_FLOAT;offset=16+(t%4)*8;}
                if(kind==Filter)offset=16+t*16;
                if(kind==AA){if(t<5||t==7){format=DXGI_FORMAT_R32G32_FLOAT;offset=16+(t%5)*8;}else offset=56+(t-5)*16;}
                elements[t+1]={"TEXCOORD",t,format,0,offset,D3D11_INPUT_PER_VERTEX_DATA,0};
            }
            hr=p.device.device->CreateInputLayout(elements,9,code->GetBufferPointer(),code->GetBufferSize(),&p.layouts[kind]);
        }
        Release(code);
        for(unsigned i=0;i<PixelCount&&SUCCEEDED(hr);++i)
        {
            if(i==ReflectionCapturePS) hr=p.Compile(0,false,&code,false,true);
            else hr=p.Compile(i<9?i:i-2,false,&code,i>=9);
            if(SUCCEEDED(hr))hr=p.device.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&p.pixels[i]);
            Release(code);
        }
        D3D11_BUFFER_DESC bd={};bd.ByteWidth=sizeof(Constants);bd.Usage=D3D11_USAGE_DYNAMIC;
        bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(SUCCEEDED(hr))hr=p.device.device->CreateBuffer(&bd,nullptr,&p.constants);
        const native_rain::LensDropTiles dry_lens={};
        D3D11_SUBRESOURCE_DATA initial_lens={&dry_lens,0,0};
        bd.ByteWidth=sizeof(dry_lens);
        if(SUCCEEDED(hr))hr=p.device.device->CreateBuffer(&bd,&initial_lens,&p.lens_constants);
        const std::uint16_t indices[]={0,1,2,2,1,3};D3D11_SUBRESOURCE_DATA data={indices,0,0};
        bd.ByteWidth=sizeof(indices);bd.BindFlags=D3D11_BIND_INDEX_BUFFER;bd.Usage=D3D11_USAGE_IMMUTABLE;bd.CPUAccessFlags=0;
        if(SUCCEEDED(hr))hr=p.device.device->CreateBuffer(&bd,&data,&p.indices);
        for(unsigned i=0;i<3&&SUCCEEDED(hr);++i)
        {
            D3D11_SAMPLER_DESC d={};d.Filter=i?D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT:D3D11_FILTER_MIN_MAG_MIP_POINT;
            d.AddressU=d.AddressV=d.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
            if(i==2)d.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
            d.ComparisonFunc=D3D11_COMPARISON_NEVER;d.MinLOD=d.MaxLOD=0;d.MaxAnisotropy=1;
            hr=p.device.device->CreateSamplerState(&d,&p.samplers[i]);
        }
        D3D11_BLEND_DESC blend={};blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        if(SUCCEEDED(hr))hr=p.device.device->CreateBlendState(&blend,&p.opaque);
        D3D11_DEPTH_STENCIL_DESC ds={};ds.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;
        ds.StencilReadMask=255;ds.StencilWriteMask=0;
        ds.FrontFace.StencilFunc=ds.BackFace.StencilFunc=D3D11_COMPARISON_LESS_EQUAL;
        ds.FrontFace.StencilFailOp=ds.FrontFace.StencilDepthFailOp=ds.FrontFace.StencilPassOp=D3D11_STENCIL_OP_KEEP;
        ds.BackFace=ds.FrontFace;
        if(SUCCEEDED(hr))hr=p.device.device->CreateDepthStencilState(&ds,&p.no_depth);
        ds.StencilEnable=TRUE;
        if(SUCCEEDED(hr))hr=p.device.device->CreateDepthStencilState(&ds,&p.stencil_geometry);
        ds.StencilEnable=FALSE;ds.DepthEnable=TRUE;
        if(SUCCEEDED(hr))hr=p.device.device->CreateDepthStencilState(&ds,&p.forward_depth);
        D3D11_RASTERIZER_DESC rs={};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
        if(SUCCEEDED(hr))hr=p.device.device->CreateRasterizerState(&rs,&p.raster);
        rs.CullMode=D3D11_CULL_BACK;rs.FrontCounterClockwise=FALSE;
        if(SUCCEEDED(hr))hr=p.device.device->CreateRasterizerState(&rs,&p.back_cull);
    }
    catch(const std::bad_alloc&) { hr=p.Fail(E_OUTOFMEMORY,"combine initialization allocation"); }
    catch(...) { hr=p.Fail(E_FAIL,"combine initialization exception"); }
    Release(code);
    if(FAILED(hr)){Destroy();return hr;}
    p.initialized=true;return S_OK;
}

HRESULT NativeWorldCombineDX11::Resize(std::uint32_t width,std::uint32_t height)
{
    Impl& p=*impl_;HRESULT hr=p.Valid();if(FAILED(hr))return hr;
    if(!width||!height)return p.Fail(E_INVALIDARG,"zero combine dimensions");
    ReleaseTargets();
    for(unsigned i=0;i<2&&SUCCEEDED(hr);++i)hr=p.CreateTarget(p.generic[i],width,height,DXGI_FORMAT_B8G8R8A8_UNORM);
    for(unsigned i=0;i<2&&SUCCEEDED(hr);++i)hr=p.CreateTarget(p.bloom[i],256,256,DXGI_FORMAT_B8G8R8A8_UNORM);
    if(SUCCEEDED(hr))hr=p.CreateTarget(p.lum64,64,64,DXGI_FORMAT_R16G16B16A16_FLOAT);
    if(SUCCEEDED(hr))hr=p.CreateTarget(p.lum8,8,8,DXGI_FORMAT_R16G16B16A16_FLOAT);
    const float initial[4]={127.f/255,127.f/255,127.f/255,127.f/255};
    for(unsigned i=0;i<4&&SUCCEEDED(hr);++i)
    { hr=p.CreateTarget(p.history[i],1,1,DXGI_FORMAT_R32_FLOAT);if(SUCCEEDED(hr))p.device.context->ClearRenderTargetView(p.history[i].target,initial); }
    if(FAILED(hr)){ReleaseTargets();return hr;}
    p.width=width;p.height=height;p.bloom_factor=p.luminance_adapt=.5f;return S_OK;
}
HRESULT NativeWorldCombineDX11::SetMipBias(float bias)
{
    Impl& p=*impl_;HRESULT hr=p.Valid();if(FAILED(hr))return hr;
    if(std::memcmp(&bias,&p.mip_bias,sizeof(bias))==0)return S_OK;
    ID3D11SamplerState* pending[3]={};
    for(unsigned i=0;i<3;++i)
    {
        D3D11_SAMPLER_DESC desc={};p.samplers[i]->GetDesc(&desc);desc.MipLODBias=bias;
        hr=p.device.device->CreateSamplerState(&desc,&pending[i]);if(FAILED(hr))break;
    }
    if(FAILED(hr))
    {
        for(auto& sampler:pending)Release(sampler);
        return p.Fail(hr,"Source combine mip bias is not accepted by D3D11");
    }
    for(unsigned i=0;i<3;++i){Release(p.samplers[i]);p.samplers[i]=pending[i];}
    p.mip_bias=bias;return S_OK;
}
HRESULT NativeWorldCombineDX11::PrepareHbao(std::uint32_t frame, const float (&projection)[4][4],
    float radius, float intensity)
{
    Impl& p=*impl_;
    p.hbao_ready=false;
    HRESULT hr=p.Valid();
    if (FAILED(hr)) return hr;
    const auto g=p.geometry.BorrowedTargets();
    if (p.phase || !g.depth || !g.normal || !p.width || !p.height ||
        g.width!=p.width || g.height!=p.height)
        return p.Fail(E_UNEXPECTED,"HBAO requires an idle combine and matching G-buffer");
    if (!std::isfinite(radius) || !std::isfinite(intensity) || radius <= 0 || intensity < 0 || intensity > 1)
        return p.Fail(E_INVALIDARG,"Invalid HBAO radius or intensity");
    // Reset sets identity until the camera updates. Level-map capture uses orthographic projection.
    // Neither can reconstruct eye depth with z = _43 / (depth - _33).
    const float sx = projection[0][0], sy = projection[1][1];
    const float sz = projection[2][2], tz = projection[3][2];
    if (projection[2][3] != 1.f || projection[3][3] != 0.f ||
        !std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz) || !std::isfinite(tz) ||
        !(sx > 0 && sy > 0 && sz >= 1 && tz < 0))
        return S_FALSE;
    hr=p.EnsureHbaoShaders();
    if (FAILED(hr)) return hr;
    const UINT slice_width=(g.width+3)/4, slice_height=(g.height+3)/4;
    if (!p.hbao_full.view)
    {
        UINT support=0;
        const UINT needed=D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW | D3D11_FORMAT_SUPPORT_SHADER_LOAD;
        const bool compact=SUCCEEDED(p.device.device->CheckFormatSupport(DXGI_FORMAT_R8_UNORM,&support)) &&
                           (support & needed)==needed;
        hr=p.CreateComputeTarget(p.hbao_depth_slices,slice_width,slice_height,16,DXGI_FORMAT_R32_FLOAT);
        if (SUCCEEDED(hr)) hr=p.CreateComputeTarget(p.hbao_visibility,g.width,g.height,1,
                                                    compact ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R32_FLOAT);
        if (SUCCEEDED(hr)) hr=p.CreateTarget(p.hbao_full,g.width,g.height,DXGI_FORMAT_R8_UNORM);
        if (FAILED(hr)) { ReleaseHbaoTargets(); return hr; }
    }
    // AO shares the first two float4s of the dynamic combine buffer.
    // Draw() uploads its own complete layout before using it.
    const Vec4 data[]={V(float(g.width),float(g.height),1.f/sx,1.f/sy),
                       V(sz,tz,radius,intensity)};
    auto* context=p.device.context;
    D3D11_MAPPED_SUBRESOURCE mapped={};
    hr=context->Map(p.constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
    if (FAILED(hr)) return p.Fail(hr,"Map HBAO constants");
    std::memcpy(mapped.pData,data,sizeof(data));
    context->Unmap(p.constants,0);
    ++p.statistics.constant_uploads;

    p.Unbind(); // The scene DSV must be detached before the CS can read its depth.
    const UINT groups_x=(slice_width+7)/8, groups_y=(slice_height+7)/8;
    context->CSSetConstantBuffers(0,1,&p.constants);
    context->CSSetShader(p.hbao_deinterleave,nullptr,0);
    context->CSSetShaderResources(0,1,&g.depth);
    context->CSSetUnorderedAccessViews(0,1,&p.hbao_depth_slices.output,nullptr);
    context->Dispatch(groups_x,groups_y,16);

    // Replace the depth UAV before reading the same array through its SRV.
    context->CSSetUnorderedAccessViews(0,1,&p.hbao_visibility.output,nullptr);
    ID3D11ShaderResourceView* slices_and_normals[]={p.hbao_depth_slices.view,g.normal};
    context->CSSetShaderResources(0,_countof(slices_and_normals),slices_and_normals);
    context->CSSetShader(p.hbao_evaluate,nullptr,0);
    context->Dispatch(groups_x,groups_y,16);

    ID3D11UnorderedAccessView* no_output=nullptr;
    ID3D11ShaderResourceView* no_inputs[2]={};
    ID3D11Buffer* no_constants=nullptr;
    context->CSSetUnorderedAccessViews(0,1,&no_output,nullptr);
    context->CSSetShaderResources(0,_countof(no_inputs),no_inputs);
    context->CSSetConstantBuffers(0,1,&no_constants);
    context->CSSetShader(nullptr,nullptr,0);

    p.TargetState(p.hbao_full.target,nullptr,g.width,g.height,nullptr,p.no_depth,p.opaque);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(p.hbao_vertex,nullptr,0);
    context->GSSetShader(nullptr,nullptr,0);
    context->HSSetShader(nullptr,nullptr,0);
    context->DSSetShader(nullptr,nullptr,0);
    context->PSSetConstantBuffers(0,1,&p.constants);
    context->PSSetSamplers(0,1,&p.samplers[0]);

    ID3D11ShaderResourceView* inputs[]={g.depth,g.normal,p.hbao_visibility.view};
    context->PSSetShaderResources(0,_countof(inputs),inputs);
    context->PSSetShader(p.hbao_filter,nullptr,0);
    context->Draw(3,0);
    p.Unbind();
    ++p.statistics.draws;
    p.hbao_frame=frame;
    p.hbao_ready=true;
    return S_OK;
}
void NativeWorldCombineDX11::ReleaseHbaoTargets()
{
    Impl& p=*impl_;
    p.hbao_ready=false;
    p.hbao_depth_slices.Clear();
    p.hbao_visibility.Clear();
    p.hbao_full.Clear();
}
void NativeWorldCombineDX11::ReleaseTargets()
{
    Impl& p=*impl_;p.Unbind();p.inputs=Inputs();p.phase=0;
    p.geometry.SetWaterReflectionSource(nullptr,nullptr);
    p.reflection_scene.Clear();
    ReleaseHbaoTargets();
    for(auto& t:p.generic)t.Clear();for(auto& t:p.bloom)t.Clear();p.lum64.Clear();p.lum8.Clear();
    for(auto& t:p.history)t.Clear();p.width=p.height=0;
}
void NativeWorldCombineDX11::Destroy()
{
    Impl& p=*impl_;ReleaseTargets();Release(p.vertex);for(auto& ps:p.pixels)Release(ps);
    Release(p.hbao_vertex);Release(p.hbao_deinterleave);Release(p.hbao_evaluate);Release(p.hbao_filter);
    for(auto& layout:p.layouts)Release(layout);Release(p.indices);Release(p.constants);
    Release(p.lens_constants);p.lens_buffer_has_drops=false;
    for(auto& s:p.samplers)Release(s);Release(p.opaque);
    Release(p.no_depth);Release(p.stencil_geometry);Release(p.forward_depth);Release(p.raster);Release(p.back_cull);
    p.initialized=false;p.mip_bias=0;p.device=NativeDeviceDX11::View();
}
HRESULT NativeWorldCombineDX11::Begin(const Frame& frame,const Inputs& inputs)
{
    Impl& p=*impl_;HRESULT hr=p.Valid();if(FAILED(hr))return hr;
    if(p.phase||!p.width||!p.height)return p.Fail(E_UNEXPECTED,"combine Begin requires idle resized owner");
    if(!inputs.depth_stencil||(!frame.menu_postprocess&&(!inputs.position||!inputs.normal||!inputs.albedo||!inputs.accumulator||!inputs.material||!inputs.environment[0]||!inputs.environment[1])))
        return p.Fail(E_INVALIDARG,"combine missing real scene inputs");
    hr=SetMipBias(frame.mip_bias);if(FAILED(hr))return hr;
    p.frame=frame;p.inputs=inputs;p.exposure_pair=(frame.frame%2)*2;p.distorted=false;
    FrameConstants(p.c,frame,p.saved_view_projection);
    p.c.material.y=!frame.menu_postprocess && p.hbao_ready && p.hbao_frame==frame.frame ? 1.f : 0.f;
    p.c.material.z=inputs.puddle_layer ? 1.f : 0.f;
    p.geometry.SetWaterReflectionSource(nullptr,nullptr);
    p.TargetState(p.generic[0].target,p.generic[1].target,p.width,p.height,inputs.depth_stencil,p.no_depth,p.opaque);
    p.phase=1;return S_OK;
}
HRESULT NativeWorldCombineDX11::Deferred()
{
    Impl& p=*impl_;if(p.phase!=1)return p.Fail(E_UNEXPECTED,"Deferred must follow sky");
    HRESULT hr=S_OK;
    if(!p.frame.menu_postprocess)
    {
        Vertex q[4];
        if(p.frame.water_reflections && p.inputs.opaque_depth)
        {
            // Thin branches, trusses and the gaps between them have independent
            // depths. Keep the G-buffer's sample grid for reflection hits.
            const unsigned w=p.width,h=p.height;
            if(!p.reflection_scene.view) {
                hr=p.CreateTarget(p.reflection_scene,w,h,DXGI_FORMAT_R16G16B16A16_FLOAT);
                if(FAILED(hr)) { p.reflection_scene.Clear(); return hr; }
            }
            MainQuad(q,float(w),float(h));
            // The capture uses SV_Position, without the legacy texel offset.
            for(auto& v:q){v.p.x-=0.5f;v.p.y-=0.5f;}
            p.TargetState(p.reflection_scene.target,nullptr,w,h,nullptr,p.no_depth,p.opaque);
            hr=p.Draw(ReflectionCapturePS,q,w,h);
            if(FAILED(hr)) return hr;
            p.c.material.x=1.f;
            p.geometry.SetWaterReflectionSource(p.reflection_scene.view,p.history[p.exposure_pair+1].view);
        }
        MainQuad(q,float(p.width),float(p.height));
        p.TargetState(p.generic[0].target,p.generic[1].target,p.width,p.height,p.inputs.depth_stencil,p.stencil_geometry,p.opaque);
        hr=p.Draw(DeferredPS,q,p.width,p.height,p.c.material.x>0.f?p.reflection_scene.view:nullptr);
    }
    if(SUCCEEDED(hr))p.phase=2;return hr;
}
HRESULT NativeWorldCombineDX11::BindForward()
{
    Impl& p=*impl_;if(p.phase!=2)return p.Fail(E_UNEXPECTED,"forward must follow deferred");
    p.TargetState(p.generic[0].target,nullptr,p.width,p.height,p.inputs.depth_stencil,p.forward_depth,p.opaque,true);
    p.phase=3;return S_OK;
}
HRESULT NativeWorldCombineDX11::Bloom()
{
    Impl& p=*impl_;if(p.phase!=3)return p.Fail(E_UNEXPECTED,"bloom must follow forward");
    Vertex q[4];Adapt(p.c,p.frame,p.bloom_factor,p.luminance_adapt);
    BloomBuild(q,float(p.width),float(p.height));
    p.TargetState(p.bloom[0].target,nullptr,256,256,nullptr,p.no_depth,p.opaque);
    HRESULT hr=p.Draw(BuildPS,q,256,256,p.generic[1].view);if(FAILED(hr))return hr;
    Luminance64(q);p.TargetState(p.lum64.target,nullptr,64,64,nullptr,p.no_depth,p.opaque);
    hr=p.Draw(Lum64PS,q,64,64,p.bloom[0].view);if(FAILED(hr))return hr;
    LuminanceReduce(q,8,64);p.TargetState(p.lum8.target,nullptr,8,8,nullptr,p.no_depth,p.opaque);
    hr=p.Draw(Lum8PS,q,8,8,p.lum64.view);if(FAILED(hr))return hr;
    LuminanceReduce(q,1,8);p.TargetState(p.history[p.exposure_pair+1].target,nullptr,1,1,nullptr,p.no_depth,p.opaque);
    hr=p.Draw(Lum1PS,q,1,1,p.lum8.view);if(FAILED(hr))return hr;++p.statistics.luminance_updates;
    for(unsigned axis=0;axis<2;++axis)
    {
        if(p.frame.fast_bloom)FastFilter(q,p.frame.bloom_kernel_b);
        else
        {
            SlowFilter(q,axis!=0);
            float kernel=p.frame.bloom_kernel_g;if(axis)kernel=kernel*float(p.height)/float(p.width);
            Weights(p.c.weights,kernel,p.frame.bloom_kernel_scale);
        }
        p.TargetState(p.bloom[1-axis].target,nullptr,256,256,nullptr,p.no_depth,p.opaque);
        hr=p.Draw(p.frame.fast_bloom?FastPS:FilterPS,q,256,256,nullptr,p.bloom[axis].view,p.frame.fast_bloom&&axis==1);
        if(FAILED(hr))return hr;
    }
    if(p.frame.menu_postprocess){const float zero[4]={};p.device.context->ClearRenderTargetView(p.bloom[0].target,zero);}
    p.phase=4;return S_OK;
}
HRESULT NativeWorldCombineDX11::BindDistortion()
{
    Impl& p=*impl_;if(p.phase!=4)return p.Fail(E_UNEXPECTED,"distortion must follow bloom");
    p.TargetState(p.generic[1].target,nullptr,p.width,p.height,p.inputs.depth_stencil,p.forward_depth,p.opaque,true);
    const float neutral[]={127.f/255,127.f/255,0,127.f/255};p.device.context->ClearRenderTargetView(p.generic[1].target,neutral);
    p.distorted=true;p.phase=5;return S_OK;
}
HRESULT NativeWorldCombineDX11::Final(ID3D11RenderTargetView* output,
    const native_rain::LensDropSprite* drops,const native_rain::LensDropLight* lights,unsigned drop_count)
{
    Impl& p=*impl_;if((p.phase!=4&&p.phase!=5)||!output)return p.Fail(E_UNEXPECTED,"Final requires bloom and real output target");
    Vertex q[4];FinalQuad(q,float(p.width),float(p.height));
    p.TargetState(output,nullptr,p.width,p.height,p.inputs.depth_stencil,p.no_depth,p.opaque);
    HRESULT hr=p.BindLensDrops(drops,lights,drop_count);if(FAILED(hr))return hr;
    unsigned pixel=p.frame.antialias?FinalAA:FinalNAA;if(p.distorted)pixel+=2;
    hr=p.Draw(pixel,q,p.width,p.height,p.generic[0].view,p.bloom[0].view);
    ID3D11Buffer* unbound=nullptr;p.device.context->PSSetConstantBuffers(1,1,&unbound);
    if(SUCCEEDED(hr))p.phase=6;return hr;
}
HRESULT NativeWorldCombineDX11::End()
{
    Impl& p=*impl_;if(p.phase!=6)return p.Fail(E_UNEXPECTED,"End requires completed final/flares/PP");
    // R2 retains the actual final/flares/complex-PP output for the later
    // CLevel HUD/UI render. Release sampled history without changing OM/state.
    p.UnbindInputs();std::swap(p.history[p.exposure_pair],p.history[p.exposure_pair+1]);
    p.geometry.SetWaterReflectionSource(nullptr,nullptr);
    p.inputs=Inputs();p.phase=0;++p.statistics.completed_frames;return S_OK;
}
void NativeWorldCombineDX11::Abort() { Impl& p=*impl_;p.Unbind();p.geometry.SetWaterReflectionSource(nullptr,nullptr);p.inputs=Inputs();p.phase=0; }
NativeWorldCombineDX11::Views NativeWorldCombineDX11::BorrowedViews() const
{
    const Impl& p=*impl_;Views v;v.low=p.generic[0].view;v.high_or_distortion=p.generic[1].view;v.bloom=p.bloom[0].view;
    v.tonemap_current=p.history[p.exposure_pair+1].view;v.tonemap_previous=p.history[p.exposure_pair].view;
    v.hbao_target=p.hbao_ready ? p.hbao_full.target : nullptr;
    v.low_target=p.generic[0].target;v.high_target=p.generic[1].target;v.width=p.width;v.height=p.height;return v;
}
NativeWorldCombineDX11::Statistics NativeWorldCombineDX11::ReadStatistics() const { return impl_->statistics; }
void NativeWorldCombineDX11::ResetStatistics() { impl_->statistics=Statistics(); }
const char* NativeWorldCombineDX11::LastDiagnostic() const { return impl_->diagnostic; }
