#include "NativeCPUAllocation.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeWorldLightingDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeWorldVertexStreamDX11.h"
#include "NativeLightingShaderTextDX11.h"
#include "NativeLightingVolumeDataDX11.h"
#include "NativeLightingTablesDX11.h"
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <array>
#include <cstring>
#include <map>
#include <string>
#include <vector>

ID3D11ShaderResourceView* NativeWorldTextureViewDX11(NativeRenderResourcesDX11&,NativeTextureDX11*,std::uint32_t);
void NativeWorldInvalidateCoreDX11(NativeRenderResourcesDX11&);
namespace {
using ShoreMapView=NativeWorldGeometryDX11::ShoreMapView;
using WaterRainView=NativeWorldGeometryDX11::WaterRainView;
constexpr unsigned SunHistorySlot=19;
static_assert(SunHistorySlot > WaterRainView::LightingSlot, "lighting SRV slots overlap");
constexpr unsigned SunContactSlot=SunHistorySlot+1;
constexpr unsigned SunContactEdgeSlot=SunContactSlot+1;
constexpr unsigned LightingResourceCount=SunContactEdgeSlot+1;
template<class T> void Release(T*& p){if(p)p->Release();p=nullptr;}
struct Target {
    ID3D11Texture2D* texture=nullptr;ID3D11RenderTargetView* rtv=nullptr;ID3D11ShaderResourceView* srv=nullptr;
    void Clear(){Release(srv);Release(rtv);Release(texture);}~Target(){Clear();}
};
struct ShadowMap {
    Target color;
    ID3D11Texture2D* texture=nullptr;
    ID3D11DepthStencilView* depth=nullptr;
    ID3D11ShaderResourceView* srv=nullptr;
    void Clear(){Release(srv);Release(depth);Release(texture);color.Clear();}
    ~ShadowMap(){Clear();}
};
struct Program {ID3D11PixelShader* shader=nullptr;unsigned resources=0,samplers=0;~Program(){Release(shader);}};
struct VertexProgram {ID3D11VertexShader* shader=nullptr;ID3D11InputLayout* layout=nullptr;~VertexProgram(){Release(layout);Release(shader);}};
struct Volume {ID3D11Buffer* vb=nullptr;ID3D11Buffer* ib=nullptr;unsigned count=0;~Volume(){Release(ib);Release(vb);}};
struct LightConstants {NativeWorldLightingConstantsDX11 source;float bounds[4],screen[4],wet_surface[4];};
static_assert(sizeof(LightConstants)==448,"Native lighting constant rows");
struct TL {float x,y,z,w;unsigned color;float u,v;};
struct TL2 {TL base;float jx,jy;};
static_assert(sizeof(TL)==28&&sizeof(TL2)==36,"Literal source TL/TL2uv");
enum Pixel {Dumb,SunMask,SunNear,SunFar,PointNone,PointShadow,PointTranslucent,SpotNone,SpotNormal,SpotFull,Copy,CopyP,ReflectedPixel,SunNearStable,SunFarBlend,PixelCount};
const char* pixel_names[]={"dumb","accum_sun_mask","accum_sun_near","accum_sun_far","accum_omni_unshadowed","accum_omni_normal","accum_omni_transluent","accum_spot_unshadowed","accum_spot_normal","accum_spot_fullsize","copy","copy_p","accum_indirect","accum_sun_near_stable","accum_sun_far_blend"};
}
struct NativeWorldLightingDX11::Impl {
    NativeDeviceDX11& device;NativeRenderResourcesDX11& core;NativeWorldGeometryDX11& geometry;NativeWorldVertexStreamDX11& ring;
    NativeWorldLightingProfileDX11 profile;std::string error;bool started=false,created=false,frame_valid=false;unsigned frame=0,width=0,height=0;std::uint64_t generation=0;
    float mip_bias=0;
    Target accumulator,temporary,null_shadow_sample;
    struct VisibilitySurface {
        ID3D11ShaderResourceView* srv=nullptr;
        ID3D11UnorderedAccessView* uav=nullptr;
        void Clear(){Release(srv); Release(uav);}
    } visibility[2];
    ID3D11Buffer* visibility_cb=nullptr;
    unsigned visibility_frame=~0u;
    bool history_valid=false;
    bool visibility_out_of_memory=false;
    ID3D11ShaderResourceView* surface_wetness=nullptr;unsigned surface_frame=0;
    bool SurfaceWetnessActive()const{return surface_wetness&&frame_valid&&surface_frame==frame;}
    void SetSurfaceWetness(ID3D11ShaderResourceView* view,unsigned source_frame){
        if(view)view->AddRef();Release(surface_wetness);surface_wetness=view;surface_frame=source_frame;
        // Remove the last frame's input before rain writes the same texture.
        if(auto* ctx=device.BorrowedView().context){ID3D11ShaderResourceView* none=nullptr;ctx->PSSetShaderResources(13,1,&none);}
    }
    ShadowMap local_shadow,sun_shadow,sun_contact;
    ShadowMap& Shadow(bool sun){return sun&&profile.sun_shadow_size!=profile.shadow_size?sun_shadow:local_shadow;}
    ID3D11Texture3D* material_texture=nullptr;ID3D11ShaderResourceView* material_srv=nullptr;
    Target jitter[4];VertexProgram volume_vs,mask_vs,screen_vs,screen1_vs;
    Program pixel[PixelCount];Volume volumes[3];ID3D11Buffer* quad_ib=nullptr;
    ID3D11Buffer* world_cb=nullptr;ID3D11Buffer* light_cb=nullptr;NativeWorldConstantsDX11 old_world={};LightConstants old_light={};bool world_valid=false,light_valid=false;
    ID3D11Buffer* water_cb=nullptr;
    NativeWorldSunDrawDX11::Water::Constants old_water={};
    bool water_valid=false;
    ID3D11SamplerState* fill_sampler=nullptr;ID3D11SamplerState* point_clamp=nullptr;ID3D11SamplerState* linear_clamp=nullptr;ID3D11SamplerState* linear_wrap=nullptr;ID3D11SamplerState* linear_nomip=nullptr;ID3D11SamplerState* material_sampler=nullptr;ID3D11SamplerState* point_wrap=nullptr;ID3D11SamplerState* compare=nullptr;
    std::map<std::array<unsigned,7>,ID3D11DepthStencilState*> depths;
    std::map<std::array<unsigned,2>,ID3D11BlendState*> blends;
    ID3D11BlendState* sun_overlap_blend=nullptr;
    std::map<std::array<unsigned,2>,ID3D11RasterizerState*> rasters;
    ID3D11VertexShader* clear_vs=nullptr;
    Impl(NativeDeviceDX11& d,NativeRenderResourcesDX11& c,NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& r):device(d),core(c),geometry(g),ring(r){}
    ~Impl(){ReleaseTargets();ReleaseSourceTargets();
        Release(visibility_cb);Release(quad_ib);Release(world_cb);Release(light_cb);Release(water_cb);Release(clear_vs);Release(fill_sampler);Release(point_clamp);Release(linear_clamp);Release(linear_wrap);Release(linear_nomip);Release(material_sampler);Release(point_wrap);Release(compare);
        Release(sun_overlap_blend);
        for(auto& p:depths)Release(p.second);for(auto& p:blends)Release(p.second);for(auto& p:rasters)Release(p.second);}
    HRESULT Fail(HRESULT hr,const std::string& text){error=text;return hr;}
    HRESULT Check(){const auto v=device.BorrowedView();if(!v.device||!v.context)return Fail(E_UNEXPECTED,"Lighting requires native device");
        if(generation&&generation!=v.device_generation)return Fail(DXGI_ERROR_DEVICE_REMOVED,"Lighting owner survived device replacement");return S_OK;}
    void Changed(){geometry.InvalidateBindings();NativeWorldInvalidateCoreDX11(core);}
    void Unbind(){ID3D11ShaderResourceView* none[LightingResourceCount]={};device.BorrowedView().context->PSSetShaderResources(0,LightingResourceCount,none);}
    void ReleaseTargets(){if(device.BorrowedView().context){Unbind();device.BorrowedView().context->OMSetRenderTargets(0,nullptr,nullptr);Changed();}
        visibility[0].Clear();visibility[1].Clear();history_valid=false;visibility_out_of_memory=false;
        Release(surface_wetness);accumulator.Clear();temporary.Clear();width=height=0;frame_valid=false;}
    void ReleaseSourceTargets(){sun_contact.Clear();sun_shadow.Clear();local_shadow.Clear();null_shadow_sample.Clear();Release(material_srv);Release(material_texture);for(auto& j:jitter)j.Clear();}
    HRESULT CreateVisibility(VisibilitySurface& out,unsigned w,unsigned h) {
        D3D11_TEXTURE2D_DESC desc={};
        desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R32_UINT;desc.Usage=D3D11_USAGE_DEFAULT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        auto* dev=device.BorrowedView().device;
        ID3D11Texture2D* tex=nullptr;
        HRESULT hr=dev->CreateTexture2D(&desc,nullptr,&tex);
        if(SUCCEEDED(hr))hr=dev->CreateShaderResourceView(tex,nullptr,&out.srv);
        if(SUCCEEDED(hr))hr=dev->CreateUnorderedAccessView(tex,nullptr,&out.uav);
        Release(tex);
        return hr;
    }
    HRESULT BindVisibility(const NativeWorldSunDrawDX11::History& params) {
        if(!visibility[0].uav && !visibility_out_of_memory) {
            HRESULT hr=S_OK;
            if(!visibility_cb)
                hr=Buffer(&visibility_cb,nullptr,sizeof(params),D3D11_BIND_CONSTANT_BUFFER,true);
            if(SUCCEEDED(hr))hr=CreateVisibility(visibility[0],width,height);
            if(SUCCEEDED(hr))hr=CreateVisibility(visibility[1],width,height);
            if(FAILED(hr)) {
                visibility[0].Clear();
                visibility[1].Clear();
                if(hr!=E_OUTOFMEMORY) return hr;
                visibility_out_of_memory=true;
            }
        }
        auto* ctx=device.BorrowedView().context;
        if(visibility_out_of_memory) {
            // An unbound cbuffer reads zero. Cascade 0 bypasses all history access.
            ID3D11Buffer* none=nullptr;
            ctx->PSSetConstantBuffers(7,1,&none);
            return S_FALSE;
        }
        const unsigned dst=frame&1;
        if(!history_valid || visibility_frame!=frame) {
            const UINT zero[4]={};
            ctx->ClearUnorderedAccessViewUint(visibility[dst].uav,zero);
            if(!history_valid) ctx->ClearUnorderedAccessViewUint(visibility[1-dst].uav,zero);
            history_valid=true;visibility_frame=frame;
        }
        D3D11_MAPPED_SUBRESOURCE mapped={};
        HRESULT hr=ctx->Map(visibility_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
        if(FAILED(hr))return hr;
        std::memcpy(mapped.pData,&params,sizeof(params));ctx->Unmap(visibility_cb,0);
        ctx->PSSetConstantBuffers(7,1,&visibility_cb);
        ctx->PSSetShaderResources(SunHistorySlot,1,&visibility[1-dst].srv);
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
            nullptr,nullptr,3,1,&visibility[dst].uav,nullptr);
        return S_OK;
    }
    void UnbindVisibility() {
        auto* ctx=device.BorrowedView().context;
        ID3D11UnorderedAccessView* uav=nullptr;
        ID3D11ShaderResourceView* srv=nullptr;
        ctx->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
            nullptr,nullptr,3,1,&uav,nullptr);
        ctx->PSSetShaderResources(SunHistorySlot,1,&srv);
    }
    HRESULT Compile(const std::string& code,const char* stage,ID3DBlob** output){
        return NativeCompileShaderDX11(code,"lighting","literal_soc_lighting",nullptr,"main",stage,
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_PACK_MATRIX_ROW_MAJOR,output,error);
    }
    HRESULT Vertex(VertexProgram& p,const std::string& code,bool screen,bool uv2){ID3DBlob* blob=nullptr;HRESULT hr=Compile(code,"vs_5_0",&blob);if(FAILED(hr))return hr;
        auto* dev=device.BorrowedView().device;hr=dev->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&p.shader);
        const D3D11_INPUT_ELEMENT_DESC elements[]={{"POSITION",0,screen?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",1,DXGI_FORMAT_R32G32_FLOAT,0,28,D3D11_INPUT_PER_VERTEX_DATA,0}};
        if(SUCCEEDED(hr))hr=dev->CreateInputLayout(elements,screen?(uv2?4:3):1,blob->GetBufferPointer(),blob->GetBufferSize(),&p.layout);Release(blob);return hr;}
    HRESULT PixelProgram(Program& p,const char* name){ID3DBlob* blob=nullptr;HRESULT hr=Compile(native_lighting_shader::Pixel(profile,name),"ps_5_0",&blob);if(FAILED(hr))return hr;
        hr=device.BorrowedView().device->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&p.shader);
        ID3D11ShaderReflection* reflect=nullptr;if(SUCCEEDED(hr))hr=D3DReflect(blob->GetBufferPointer(),blob->GetBufferSize(),__uuidof(ID3D11ShaderReflection),reinterpret_cast<void**>(&reflect));
        if(SUCCEEDED(hr)){D3D11_SHADER_DESC desc={};reflect->GetDesc(&desc);for(unsigned i=0;i<desc.BoundResources;++i){D3D11_SHADER_INPUT_BIND_DESC b={};reflect->GetResourceBindingDesc(i,&b);
            if(b.Type==D3D_SIT_TEXTURE||b.Type==D3D_SIT_STRUCTURED)p.resources|=1u<<b.BindPoint;else if(b.Type==D3D_SIT_SAMPLER)p.samplers|=1u<<b.BindPoint;}}
        Release(reflect);Release(blob);return hr;}
    HRESULT Buffer(ID3D11Buffer** out,const void* data,UINT size,UINT bind,bool dynamic=false){D3D11_BUFFER_DESC desc={};desc.ByteWidth=size;desc.BindFlags=bind;
        desc.Usage=dynamic?D3D11_USAGE_DYNAMIC:D3D11_USAGE_IMMUTABLE;desc.CPUAccessFlags=dynamic?D3D11_CPU_ACCESS_WRITE:0;D3D11_SUBRESOURCE_DATA initial={data,0,0};
        return device.BorrowedView().device->CreateBuffer(&desc,data?&initial:nullptr,out);}
    HRESULT Texture(Target& out,unsigned w,unsigned h,DXGI_FORMAT format,const void* bytes=nullptr){D3D11_TEXTURE2D_DESC desc={};desc.Width=w;desc.Height=h;desc.ArraySize=desc.MipLevels=1;
        desc.Format=format;desc.SampleDesc.Count=1;desc.Usage=bytes?D3D11_USAGE_IMMUTABLE:D3D11_USAGE_DEFAULT;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|(bytes?0:D3D11_BIND_RENDER_TARGET);
        D3D11_SUBRESOURCE_DATA initial={bytes,w*4,0};auto* dev=device.BorrowedView().device;HRESULT hr=dev->CreateTexture2D(&desc,bytes?&initial:nullptr,&out.texture);
        if(SUCCEEDED(hr))hr=dev->CreateShaderResourceView(out.texture,nullptr,&out.srv);if(SUCCEEDED(hr)&&!bytes)hr=dev->CreateRenderTargetView(out.texture,nullptr,&out.rtv);return hr;}
    HRESULT Sampler(ID3D11SamplerState** out,D3D11_FILTER filter,D3D11_TEXTURE_ADDRESS_MODE address,bool mip=true,bool comparison=false){D3D11_SAMPLER_DESC desc={};desc.Filter=filter;
        desc.AddressU=desc.AddressV=desc.AddressW=address;desc.ComparisonFunc=comparison?D3D11_COMPARISON_LESS_EQUAL:D3D11_COMPARISON_NEVER;desc.MinLOD=0;desc.MaxLOD=mip?D3D11_FLOAT32_MAX:0;desc.MaxAnisotropy=1;desc.MipLODBias=mip_bias;
        return device.BorrowedView().device->CreateSamplerState(&desc,out);}
    HRESULT State(unsigned depth,bool write,unsigned stencil_ref,unsigned read,unsigned mask,unsigned zfail,unsigned pass,unsigned cull,unsigned color,bool additive,bool scissor=false,bool preserve_color=false){
        auto* dev=device.BorrowedView().device;auto* ctx=device.BorrowedView().context;HRESULT hr=S_OK;
        const std::array<unsigned,7> key={{depth,unsigned(write),read,mask,zfail,pass,unsigned(stencil_ref!=~0u)}};auto found=depths.find(key);
        if(found==depths.end()){D3D11_DEPTH_STENCIL_DESC d={};d.DepthEnable=TRUE;d.DepthWriteMask=write?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;d.DepthFunc=D3D11_COMPARISON_FUNC(depth);
            d.StencilEnable=stencil_ref!=~0u;d.StencilReadMask=BYTE(read);d.StencilWriteMask=BYTE(mask);d.FrontFace.StencilFunc=D3D11_COMPARISON_LESS_EQUAL;
            d.FrontFace.StencilFailOp=D3D11_STENCIL_OP_KEEP;d.FrontFace.StencilDepthFailOp=D3D11_STENCIL_OP(zfail);d.FrontFace.StencilPassOp=D3D11_STENCIL_OP(pass);d.BackFace=d.FrontFace;
            ID3D11DepthStencilState* value=nullptr;hr=dev->CreateDepthStencilState(&d,&value);if(FAILED(hr))return hr;found=depths.emplace(key,value).first;}
        ctx->OMSetDepthStencilState(found->second,stencil_ref==~0u?0:stencil_ref);
        const std::array<unsigned,2> bk={{color,additive?1u:preserve_color?2u:0u}};auto bf=blends.find(bk);if(bf==blends.end()){D3D11_BLEND_DESC d={};auto& b=d.RenderTarget[0];b.RenderTargetWriteMask=BYTE(color);b.BlendEnable=additive||preserve_color;
            b.SrcBlend=b.SrcBlendAlpha=preserve_color?D3D11_BLEND_ZERO:D3D11_BLEND_ONE;b.DestBlend=b.DestBlendAlpha=additive||preserve_color?D3D11_BLEND_ONE:D3D11_BLEND_ZERO;b.BlendOp=b.BlendOpAlpha=D3D11_BLEND_OP_ADD;
            ID3D11BlendState* value=nullptr;hr=dev->CreateBlendState(&d,&value);if(FAILED(hr))return hr;bf=blends.emplace(bk,value).first;}ctx->OMSetBlendState(bf->second,nullptr,~0u);
        const std::array<unsigned,2> rk={{cull,unsigned(scissor)}};auto rf=rasters.find(rk);if(rf==rasters.end()){D3D11_RASTERIZER_DESC d={};d.FillMode=D3D11_FILL_SOLID;d.CullMode=cull==1?D3D11_CULL_NONE:(cull==2?D3D11_CULL_FRONT:D3D11_CULL_BACK);
            d.DepthClipEnable=TRUE;d.ScissorEnable=scissor;ID3D11RasterizerState* value=nullptr;hr=dev->CreateRasterizerState(&d,&value);if(FAILED(hr))return hr;rf=rasters.emplace(rk,value).first;}ctx->RSSetState(rf->second);return S_OK;
    }
    HRESULT Constants(const NativeWorldLightingConstantsDX11& input,const NativeWorldDepthBoundsDX11& bounds,unsigned w,unsigned h,unsigned origin_x=0,unsigned origin_y=0){
        NativeWorldConstantsDX11 world={};std::memcpy(world.world_view_projection,input.world_view_projection,64);std::memcpy(world.material,input.material,16);world.raster[0]=1.f/w;world.raster[1]=-1.f/h;
        LightConstants light={};light.source=input;light.bounds[0]=bounds.enabled?1.f:0.f;light.bounds[1]=bounds.minimum;light.bounds[2]=bounds.maximum;
        light.screen[0]=1.f/w;light.screen[1]=1.f/h;light.screen[2]=float(origin_x);light.screen[3]=float(origin_y);
        light.wet_surface[0]=SurfaceWetnessActive()?1.f:0.f;
        auto* ctx=device.BorrowedView().context;D3D11_MAPPED_SUBRESOURCE mapped={};HRESULT hr=S_OK;
        if(!world_valid||std::memcmp(&old_world,&world,sizeof(world))){hr=ctx->Map(world_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);if(FAILED(hr))return hr;std::memcpy(mapped.pData,&world,sizeof(world));ctx->Unmap(world_cb,0);old_world=world;world_valid=true;}
        if(!light_valid||std::memcmp(&old_light,&light,sizeof(light))){hr=ctx->Map(light_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);if(FAILED(hr))return hr;std::memcpy(mapped.pData,&light,sizeof(light));ctx->Unmap(light_cb,0);old_light=light;light_valid=true;}
        ctx->VSSetConstantBuffers(0,1,&world_cb);ctx->PSSetConstantBuffers(0,1,&world_cb);ctx->VSSetConstantBuffers(2,1,&light_cb);ctx->PSSetConstantBuffers(2,1,&light_cb);return S_OK;
    }
    void BindTarget(bool scratch,bool bounds){Unbind();auto g=geometry.BorrowedTargets();auto* ctx=device.BorrowedView().context;auto* target=scratch?temporary.rtv:accumulator.rtv;
        ctx->OMSetRenderTargets(1,&target,bounds?g.depth_read_only:g.depth_target);D3D11_VIEWPORT vp={0,0,float(width),float(height),0,1};ctx->RSSetViewports(1,&vp);
        ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);Changed();}
    HRESULT WaterConstants(const NativeWorldSunDrawDX11::Water::Constants& water)
    {
        auto* ctx=device.BorrowedView().context;
        if(!water_valid || std::memcmp(&water,&old_water,sizeof(water))){
            D3D11_MAPPED_SUBRESOURCE mapped={};
            HRESULT hr=ctx->Map(water_cb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
            if(FAILED(hr))return hr;
            std::memcpy(mapped.pData,&water,sizeof(water));ctx->Unmap(water_cb,0);
            old_water=water;water_valid=true;
        }
        ctx->PSSetConstantBuffers(3,1,&water_cb);
        return S_OK;
    }
    void Resources(Pixel index,NativeTextureDX11* projector,unsigned time,bool trans,bool sun,bool copy,bool bounds,
                   const NativeWorldSunDrawDX11::Water* water=nullptr){
        auto g=geometry.BorrowedTargets();ID3D11ShaderResourceView* views[LightingResourceCount]={};ID3D11SamplerState* samplers[16]={};auto& p=pixel[index];
        auto* ctx=device.BorrowedView().context;
        if (sun && (p.resources & (1u<<SunContactSlot))) views[SunContactSlot]=sun_contact.srv;
        if (sun && (p.resources & (1u<<SunContactEdgeSlot))) views[SunContactEdgeSlot]=sun_contact.color.srv;
        views[0]=g.position;views[1]=g.normal;views[2]=material_srv;views[3]=accumulator.srv;auto& shadow=Shadow(sun);views[5]=profile.hardware_shadow?shadow.srv:shadow.color.srv;
        if(p.resources&(1u<<4))views[4]=trans?ShadowColorSample(sun):NativeWorldTextureViewDX11(core,projector,time);
        for(unsigned i=0;i<4;++i)views[6+i]=jitter[i].srv;views[10]=bounds?g.depth:nullptr;views[11]=copy?temporary.srv:nullptr;
        views[13]=SurfaceWetnessActive()?surface_wetness:nullptr;
        if(water){
            views[9]=water->direct.depth; // jitter3 is unused by all directional sun variants
            views[11]=water->ripple_normal; // The directional pass can reuse the accumulator-copy texture slot.
            views[12]=water->vertical;views[14]=water->grid.lookup;views[15]=water->grid.triangles;
            if(p.resources&(1u<<16))views[16]=water->horizontal;
            if(p.resources&(1u<<ShoreMapView::LightingTextureSlot)){
                const auto shore=geometry.BorrowedLevelShoreMap();
                views[ShoreMapView::LightingTextureSlot]=shore.distance;
                ctx->PSSetConstantBuffers(ShoreMapView::LightingConstantsSlot,1,&shore.world_to_uv);
            }
            if(p.resources&(1u<<WaterRainView::LightingSlot)){
                const auto rain=geometry.BorrowedWaterRainView();
                views[WaterRainView::LightingSlot]=rain.depth;
                samplers[WaterRainView::SamplerSlot]=rain.sampler;
                ctx->PSSetConstantBuffers(WaterRainView::ConstantsSlot,1,&rain.projection);
            }
            samplers[12]=linear_wrap;
        }
        samplers[0]=samplers[1]=samplers[3]=point_clamp;samplers[2]=material_sampler;
        samplers[4]=trans?linear_nomip:(sun?linear_wrap:(index==SpotNone||index==SpotNormal||index==SpotFull?linear_clamp:linear_wrap));
        samplers[5]=profile.hardware_pcf?linear_nomip:point_clamp;for(unsigned i=6;i<10;++i)samplers[i]=point_wrap;samplers[11]=point_clamp;samplers[14]=compare;
        if(water) samplers[9]=water->direct.sampler;
        for(unsigned i=0;i<16;++i){if(!(p.resources&(1u<<i)))views[i]=nullptr;if(!(p.samplers&(1u<<i)))samplers[i]=nullptr;}
        ctx->PSSetShader(p.shader,nullptr,0);ctx->PSSetShaderResources(0,LightingResourceCount,views);ctx->PSSetSamplers(0,16,samplers);
    }
    ID3D11ShaderResourceView* ShadowColorSample(bool sun=false){auto& map=Shadow(sun);return map.color.srv?map.color.srv:null_shadow_sample.srv;}
    HRESULT SourceTargets(RandomInt random,void* owner){auto* dev=device.BorrowedView().device;HRESULT hr=S_OK;
        const auto material=native_lighting_tables::Material();D3D11_TEXTURE3D_DESC md={};md.Width=128;md.Height=256;md.Depth=4;md.MipLevels=1;md.Format=DXGI_FORMAT_R8G8B8A8_UNORM;md.Usage=D3D11_USAGE_IMMUTABLE;md.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA mi={material.data(),128*4,128*256*4};hr=dev->CreateTexture3D(&md,&mi,&material_texture);if(SUCCEEDED(hr))hr=dev->CreateShaderResourceView(material_texture,nullptr,&material_srv);
    if(FAILED(hr))return Fail(hr,"Source material LUT allocation failed");
    std::vector<unsigned> noise[4];for(auto& n:noise)n.resize(64*64);auto rand=[&](int low,int high){return random(owner,low,high);};
    for(unsigned i=0;i<64*64;++i){unsigned values[4];native_lighting_tables::Jitter(values,rand);for(unsigned j=0;j<4;++j)noise[j][i]=values[j];}
    for(unsigned j=0;j<4&&SUCCEEDED(hr);++j)hr=Texture(jitter[j],64,64,DXGI_FORMAT_R8G8B8A8_SNORM,noise[j].data());if(FAILED(hr))return Fail(hr,"Source jitter allocation failed");
    auto allocate_shadow=[&](ShadowMap& map,unsigned size,bool depth_only=false)->HRESULT {
    D3D11_TEXTURE2D_DESC sd={};sd.Width=sd.Height=size;sd.MipLevels=sd.ArraySize=1;sd.Format=DXGI_FORMAT_R24G8_TYPELESS;sd.SampleDesc.Count=1;sd.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
    hr=dev->CreateTexture2D(&sd,nullptr,&map.texture);D3D11_DEPTH_STENCIL_VIEW_DESC dd={};dd.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;dd.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
    if(SUCCEEDED(hr))hr=dev->CreateDepthStencilView(map.texture,&dd,&map.depth);D3D11_SHADER_RESOURCE_VIEW_DESC sv={};sv.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sv.Texture2D.MipLevels=1;
    if(SUCCEEDED(hr))hr=dev->CreateShaderResourceView(map.texture,&sv,&map.srv);
    if(SUCCEEDED(hr)&&!depth_only&&(!profile.hardware_shadow||!profile.null_shadow_color))hr=Texture(map.color,size,size,profile.hardware_shadow?DXGI_FORMAT_B5G6R5_UNORM:DXGI_FORMAT_R32_FLOAT);
        return hr;
    };
    hr=allocate_shadow(local_shadow,profile.shadow_size);
    if(SUCCEEDED(hr)&&profile.sun_shadow_size!=profile.shadow_size)hr=allocate_shadow(sun_shadow,profile.sun_shadow_size);
    if(SUCCEEDED(hr)&&profile.hardware_pcf&&profile.fp16_blend&&!profile.static_sun&&!profile.sun_filter) {
        hr=allocate_shadow(sun_contact,profile.sun_shadow_size,true);
        if(hr==E_OUTOFMEMORY){sun_contact.Clear();hr=S_OK;}
        if (SUCCEEDED(hr) && sun_contact.depth) {
            hr=Texture(sun_contact.color,profile.sun_shadow_size,profile.sun_shadow_size,DXGI_FORMAT_R16G16_FLOAT);
            if (SUCCEEDED(hr)) hr=geometry.PrepareSunContactEdges();
            // A depth-only contact map remains usable when silhouette storage
            // or its shader objects do not fit on this device.
            if (hr==E_OUTOFMEMORY) { sun_contact.color.Clear(); hr=S_OK; }
        }
    }
    if(SUCCEEDED(hr)&&profile.hardware_shadow&&profile.null_shadow_color){
        // Selected D3D9 NULL format has no writable color storage. Its sampled
        // value is RGBA(0,0,0,1), measured before/after clear and shader draws.
        // A null D3D11 SRV returns alpha zero and is not equivalent.
        const unsigned black_alpha_one=0xff000000u;
        hr=Texture(null_shadow_sample,1,1,DXGI_FORMAT_R8G8B8A8_UNORM,&black_alpha_one);
    }
    if(FAILED(hr))return Fail(hr,"Source shadow atlas allocation failed");return S_OK;}
    HRESULT Quad(float z,bool uv2,bool jitter_uv,bool optimize=false,unsigned quad_width=0,unsigned quad_height=0){unsigned offset=0;void* data=nullptr;const unsigned stride=uv2?36:28;HRESULT hr=ring.Lock(4,stride,offset,data);if(FAILED(hr))return hr;
        const float w=float(quad_width?quad_width:width),h=float(quad_height?quad_height:height),eps=optimize?.0000001f:.0000100f,u0=optimize?0:.5f/w,u1=optimize?0:(w+.5f)/w,v0=optimize?0:.5f/h,v1=optimize?0:(h+.5f)/h;
        TL vertices[4]={{eps,h+eps,z,1,~0u,u0,v1},{eps,eps,z,1,~0u,u0,v0},{w+eps,h+eps,z,1,~0u,u1,v1},{w+eps,eps,z,1,~0u,u1,v0}};
        const float j0=.5f/64.f,j1=w/64.f+j0;
        for(unsigned i=0;i<4;++i){std::memcpy(static_cast<char*>(data)+i*stride,&vertices[i],sizeof(TL));if(uv2){float j[2]={jitter_uv?(i>=2?j1:j0):vertices[i].u,jitter_uv?((i&1)?j0:j1):vertices[i].v};std::memcpy(static_cast<char*>(data)+i*stride+28,j,8);}}
        hr=ring.Unlock(4,stride);if(FAILED(hr))return hr;auto* buffer=geometry.BorrowedVertexBuffer(*ring.BorrowedBuffer());if(!buffer)return Fail(E_UNEXPECTED,"Lighting shared ring is still mapped");
        auto* ctx=device.BorrowedView().context;const UINT zero=0;ctx->IASetVertexBuffers(0,1,&buffer,&stride,&zero);ctx->IASetIndexBuffer(quad_ib,DXGI_FORMAT_R16_UINT,0);
        auto& program=uv2?screen_vs:screen1_vs;ctx->IASetInputLayout(program.layout);ctx->VSSetShader(program.shader,nullptr,0);ctx->DrawIndexed(6,0,offset);return S_OK;
    }
    void DrawVolume(unsigned index,bool mask){auto& v=volumes[index];auto& program=mask?mask_vs:volume_vs;auto* ctx=device.BorrowedView().context;const UINT stride=12,offset=0;
        ctx->IASetVertexBuffers(0,1,&v.vb,&stride,&offset);ctx->IASetIndexBuffer(v.ib,DXGI_FORMAT_R16_UINT,0);ctx->IASetInputLayout(program.layout);ctx->VSSetShader(program.shader,nullptr,0);ctx->DrawIndexed(v.count,0,0);}
};
NativeWorldLightingDX11::NativeWorldLightingDX11(NativeDeviceDX11& d,NativeRenderResourcesDX11& c,NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& r):impl_(new Impl(d,c,g,r)){}
NativeWorldLightingDX11::~NativeWorldLightingDX11(){delete impl_;}
HRESULT NativeWorldLightingDX11::Create(const NativeWorldLightingProfileDX11& profile,RandomInt random,void* owner){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    if(p.started||!random||!profile.shadow_size||!profile.sun_shadow_size||profile.hardware_pcf&&!profile.hardware_shadow)return p.Fail(E_INVALIDARG,"Invalid lighting profile/random callback or duplicate Create");
    if(profile.hardware_shadow&&!profile.hardware_pcf)return p.Fail(E_NOTIMPL,"Source DF24/FETCH4 device profile is not implemented by this owner");
    if(profile.sun_filter)return p.Fail(E_NOTIMPL,"Source -sunfilter HWPCF shader is invalid: accum_sun_far uses undefined sample_hw; no formula substitution");
    p.started=true;p.profile=profile;p.generation=p.device.BorrowedView().device_generation;auto* dev=p.device.BorrowedView().device;
    hr=p.Vertex(p.volume_vs,native_lighting_shader::VolumeVertex(profile,false),false,false);if(SUCCEEDED(hr))hr=p.Vertex(p.mask_vs,native_lighting_shader::VolumeVertex(profile,true),false,false);
    if(SUCCEEDED(hr))hr=p.Vertex(p.screen_vs,native_lighting_shader::ScreenVertex(profile),true,true);if(SUCCEEDED(hr))hr=p.Vertex(p.screen1_vs,native_lighting_shader::ScreenVertex(profile,false),true,false);
    const bool stable_sun=profile.hardware_pcf && profile.fp16_blend && !profile.static_sun;
    const unsigned program_count=stable_sun?PixelCount:SunNearStable;
    for(unsigned i=0;i<program_count&&SUCCEEDED(hr);++i)hr=p.PixelProgram(p.pixel[i],pixel_names[i]);
    if(FAILED(hr))return hr;
    if(stable_sun){
        // The second shader output supplies only the transition weight. One bound
        // render target keeps both diffuse RGB and the separate specular channel.
        D3D11_BLEND_DESC desc={};
        auto& target=desc.RenderTarget[0];
        target.BlendEnable=TRUE;
        target.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        target.SrcBlend=target.SrcBlendAlpha=D3D11_BLEND_SRC1_ALPHA;
        target.DestBlend=target.DestBlendAlpha=D3D11_BLEND_INV_SRC1_ALPHA;
        target.BlendOp=target.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        hr=dev->CreateBlendState(&desc,&p.sun_overlap_blend);
        if(FAILED(hr))return p.Fail(hr,"Surface sun cascade blend state creation failed");
    }
    const char* clear="#include \"native/clear.vs\"\n";
    ID3DBlob* blob=nullptr;hr=p.Compile(clear,"vs_5_0",&blob);if(SUCCEEDED(hr))hr=dev->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&p.clear_vs);Release(blob);if(FAILED(hr))return hr;
    const unsigned short quad[]={0,1,2,3,2,1};hr=p.Buffer(&p.quad_ib,quad,sizeof(quad),D3D11_BIND_INDEX_BUFFER);
    if(SUCCEEDED(hr))hr=p.Buffer(&p.world_cb,nullptr,sizeof(NativeWorldConstantsDX11),D3D11_BIND_CONSTANT_BUFFER,true);
    if(SUCCEEDED(hr))hr=p.Buffer(&p.light_cb,nullptr,sizeof(LightConstants),D3D11_BIND_CONSTANT_BUFFER,true);
    if(SUCCEEDED(hr))hr=p.Buffer(&p.water_cb,nullptr,sizeof(p.old_water),D3D11_BIND_CONSTANT_BUFFER,true);
    using namespace native_lighting_volume;
    const void* vertex_data[]={point_vertices,spot_vertices,omnipart_vertices};const UINT vertex_size[]={sizeof(point_vertices),sizeof(spot_vertices),sizeof(omnipart_vertices)};
    const void* index_data[]={point_indices,spot_indices,omnipart_indices};const UINT index_size[]={sizeof(point_indices),sizeof(spot_indices),sizeof(omnipart_indices)};
    for(unsigned i=0;i<3&&SUCCEEDED(hr);++i){hr=p.Buffer(&p.volumes[i].vb,vertex_data[i],vertex_size[i],D3D11_BIND_VERTEX_BUFFER);if(SUCCEEDED(hr))hr=p.Buffer(&p.volumes[i].ib,index_data[i],index_size[i],D3D11_BIND_INDEX_BUFFER);p.volumes[i].count=index_size[i]/2;}
    if(FAILED(hr))return p.Fail(hr,"Lighting volume/constant buffer allocation failed");
    if(SUCCEEDED(hr))hr=p.Sampler(&p.fill_sampler,D3D11_FILTER_ANISOTROPIC,D3D11_TEXTURE_ADDRESS_WRAP);
    if(SUCCEEDED(hr))hr=p.Sampler(&p.point_clamp,D3D11_FILTER_MIN_MAG_MIP_POINT,D3D11_TEXTURE_ADDRESS_CLAMP,false);
    if(SUCCEEDED(hr))hr=p.Sampler(&p.linear_clamp,D3D11_FILTER_MIN_MAG_MIP_LINEAR,D3D11_TEXTURE_ADDRESS_CLAMP);
    if(SUCCEEDED(hr))hr=p.Sampler(&p.linear_wrap,D3D11_FILTER_MIN_MAG_MIP_LINEAR,D3D11_TEXTURE_ADDRESS_WRAP);
    if(SUCCEEDED(hr))hr=p.Sampler(&p.linear_nomip,D3D11_FILTER_MIN_MAG_MIP_LINEAR,D3D11_TEXTURE_ADDRESS_CLAMP,false);
    if(SUCCEEDED(hr))hr=p.Sampler(&p.point_wrap,D3D11_FILTER_MIN_MAG_MIP_POINT,D3D11_TEXTURE_ADDRESS_WRAP,false);
    if(SUCCEEDED(hr))hr=p.Sampler(&p.compare,D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT,D3D11_TEXTURE_ADDRESS_CLAMP,false,true);
    if(SUCCEEDED(hr)){D3D11_SAMPLER_DESC desc={};p.linear_nomip->GetDesc(&desc);desc.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;hr=dev->CreateSamplerState(&desc,&p.material_sampler);}
    if(FAILED(hr))return p.Fail(hr,"Lighting sampler creation failed");
    hr=p.SourceTargets(random,owner);if(FAILED(hr))return hr;p.created=true;return S_OK;
}
HRESULT NativeWorldLightingDX11::Resize(std::uint32_t w,std::uint32_t h){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;if(!p.created||!w||!h)return p.Fail(E_INVALIDARG,"Lighting Resize requires Create and dimensions");
    if(w==p.width&&h==p.height)return S_OK;p.ReleaseTargets();hr=p.Texture(p.accumulator,w,h,DXGI_FORMAT_R16G16B16A16_FLOAT);if(SUCCEEDED(hr)&&!p.profile.fp16_blend)hr=p.Texture(p.temporary,w,h,DXGI_FORMAT_R16G16B16A16_FLOAT);
    if(FAILED(hr)){p.ReleaseTargets();return p.Fail(hr,"Accumulator allocation failed");}p.width=w;p.height=h;return S_OK;}
HRESULT NativeWorldLightingDX11::ResetSourceTargets(RandomInt random,void* owner){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    if(!p.created||!random)return p.Fail(E_INVALIDARG,"Source target reset requires a complete owner and source random callback");
    p.ReleaseTargets();p.ReleaseSourceTargets();p.created=false;hr=p.SourceTargets(random,owner);if(SUCCEEDED(hr))p.created=true;return hr;}
HRESULT NativeWorldLightingDX11::SetMipBias(float bias){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;if(!p.created)return p.Fail(E_UNEXPECTED,"Sampler update requires lighting Create");
    if(std::memcmp(&bias,&p.mip_bias,sizeof(bias))==0)return S_OK;
    ID3D11SamplerState** slots[]={&p.point_clamp,&p.linear_clamp,&p.linear_wrap,&p.linear_nomip,&p.material_sampler,&p.point_wrap,&p.compare,&p.fill_sampler};ID3D11SamplerState* pending[8]={};
    for(unsigned i=0;i<8;++i){D3D11_SAMPLER_DESC desc={};(*slots[i])->GetDesc(&desc);desc.MipLODBias=bias;hr=p.device.BorrowedView().device->CreateSamplerState(&desc,&pending[i]);if(FAILED(hr))break;}
    if(FAILED(hr)){for(auto& s:pending)Release(s);return p.Fail(hr,"Source lighting mip bias is not accepted by D3D11");}
    for(unsigned i=0;i<8;++i){Release(*slots[i]);*slots[i]=pending[i];}p.mip_bias=bias;return S_OK;}
void NativeWorldLightingDX11::ReleaseTargets(){impl_->ReleaseTargets();}
void NativeWorldLightingDX11::SetSurfaceWetness(ID3D11ShaderResourceView* view,std::uint32_t source_frame){impl_->SetSurfaceWetness(view,source_frame);}
bool NativeWorldLightingDX11::UsesWaterCaustics() const
{
    return (impl_->pixel[SunNear].resources&(1u<<15))!=0;
}
NativeWorldLightingDX11::Targets NativeWorldLightingDX11::BorrowedTargets()const{return {impl_->accumulator.srv,impl_->accumulator.rtv,impl_->material_srv,impl_->width,impl_->height};}
NativeWorldLightingDX11::ShadowTargets NativeWorldLightingDX11::BorrowedShadowTargets(bool sun)const{auto& p=*impl_;auto& map=p.Shadow(sun);return {p.profile.hardware_shadow?map.srv:map.color.srv,map.depth,p.ShadowColorSample(sun),map.color.rtv,sun?p.profile.sun_shadow_size:p.profile.shadow_size};}
ID3D11RenderTargetView* NativeWorldLightingDX11::SunContactEdges() const
{
    return impl_->sun_contact.color.rtv;
}
ID3D11DepthStencilView* NativeWorldLightingDX11::BeginSunContact() {
    auto& p=*impl_;
    if(p.sun_contact.depth) {
        auto* ctx=p.device.BorrowedView().context;
        ID3D11ShaderResourceView* none[2]={};ctx->PSSetShaderResources(SunContactSlot,2,none);
        ctx->ClearDepthStencilView(p.sun_contact.depth,D3D11_CLEAR_DEPTH,1.f,0);
    }
    return p.sun_contact.depth;
}
ID3D11ShaderResourceView* NativeWorldLightingDX11::BorrowedMaterialLUT()const{return impl_->material_srv;}
NativeWorldLightingDX11::JitterInput NativeWorldLightingDX11::BorrowedJitter0()const
{
    return {impl_->jitter[0].srv,impl_->point_wrap};
}
HRESULT NativeWorldLightingDX11::BeginAccumulator(std::uint32_t frame){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;const auto g=p.geometry.BorrowedTargets();
    if(!p.accumulator.rtv||g.width!=p.width||g.height!=p.height)return p.Fail(E_UNEXPECTED,"Lighting/G-buffer dimensions disagree");
    if(p.surface_wetness&&p.surface_frame!=frame)p.SetSurfaceWetness(nullptr,frame);
    const bool first=!p.frame_valid||p.frame!=frame;p.BindTarget(!first&&!p.profile.fp16_blend,false);
    if(first){const float zero[4]={};p.device.BorrowedView().context->ClearRenderTargetView(p.accumulator.rtv,zero);p.frame=frame;p.frame_valid=true;}return S_OK;}
HRESULT NativeWorldLightingDX11::SunMask(const NativeWorldSunDrawDX11& draw){auto& p=*impl_;HRESULT checked=p.Check();if(FAILED(checked))return checked;if(!p.frame_valid)return p.Fail(E_UNEXPECTED,"SunMask before BeginAccumulator");
    p.BindTarget(!p.profile.fp16_blend,false);auto constants=draw.constants;std::memcpy(constants.light_direction,draw.mask_direction,16);NativeWorldDepthBoundsDX11 none;
    HRESULT hr=p.Constants(constants,none,p.width,p.height);if(SUCCEEDED(hr))hr=p.State(8,false,draw.marker,1,255,1,3,1,0,false,false,true);if(FAILED(hr))return hr;
    p.Resources(::SunMask,nullptr,0,false,true,false,false);hr=p.Quad(.0000001f,false,false);if(SUCCEEDED(hr)&&p.profile.nv_stencil)hr=OptimizeStencil(draw.marker,255);return hr;}
HRESULT NativeWorldLightingDX11::Sun(const NativeWorldSunDrawDX11& draw){auto& p=*impl_;HRESULT checked=p.Check();if(FAILED(checked))return checked;if(!p.frame_valid||draw.phase==NativeWorldSunDrawDX11::Luminance)return p.Fail(E_NOTIMPL,"Sun requires active accumulator and unfiltered near/far source path");
    if(!draw.cloud_mask)return p.Fail(E_INVALIDARG,"Source USE_SUNMASK requires r2_sunmask texture");
    const bool near_phase=draw.phase==NativeWorldSunDrawDX11::Near;
    const bool stable=p.sun_overlap_blend && draw.constants.lightmap[2]>0;
    const bool mix_far=stable && !near_phase && draw.constants.lightmap[1]>draw.constants.lightmap[0];
    const Pixel program=near_phase?(stable?SunNearStable:SunNear):(mix_far?SunFarBlend:SunFar);
    const bool caustic_shader=(p.pixel[program].resources&(1u<<15))!=0;
    const bool temporal=(p.pixel[program].resources&(1u<<SunHistorySlot))!=0;
    const bool sample_depth=draw.depth_bounds.enabled || stable || (caustic_shader&&draw.water.vertical&&draw.water.horizontal);
    p.BindTarget(!p.profile.fp16_blend,sample_depth);
    HRESULT hr=p.Constants(draw.constants,draw.depth_bounds,p.width,p.height);if(SUCCEEDED(hr))hr=p.State(draw.depth_bounds.enabled?8:(draw.phase==NativeWorldSunDrawDX11::Near?5:4),false,draw.marker,255,0,1,1,1,15,false);
    if(FAILED(hr))return hr;
    if(mix_far)p.device.BorrowedView().context->OMSetBlendState(p.sun_overlap_blend,nullptr,~0u);
    if(caustic_shader){
        hr=p.WaterConstants(draw.water.constants);if(FAILED(hr))return hr;
        p.device.BorrowedView().context->PSSetConstantBuffers(4,1,&draw.water.direct.constants);
    }
    p.Resources(program,draw.cloud_mask,draw.continual_time,false,true,false,sample_depth,&draw.water);
    if(temporal) {
        hr=p.BindVisibility(draw.history);
        if(FAILED(hr))return p.Fail(hr,"Sun visibility history bind failed");
    }
    hr=p.Quad(draw.clip_depth,true,true);
    if(temporal)p.UnbindVisibility();
    return hr;}
HRESULT NativeWorldLightingDX11::SunBlend(std::uint32_t marker){auto& p=*impl_;HRESULT checked=p.Check();if(FAILED(checked))return checked;if(!p.frame_valid)return p.Fail(E_UNEXPECTED,"SunBlend before BeginAccumulator");if(p.profile.fp16_blend)return S_OK;p.BindTarget(false,false);NativeWorldLightingConstantsDX11 constants={};NativeWorldDepthBoundsDX11 none;
    HRESULT hr=p.Constants(constants,none,p.width,p.height);if(SUCCEEDED(hr))hr=p.State(8,false,marker,255,0,1,1,1,15,false);if(FAILED(hr))return hr;p.Resources(Copy,nullptr,0,false,false,true,false);return p.Quad(.0000001f,true,false);}
HRESULT NativeWorldLightingDX11::Local(const NativeWorldLocalDrawDX11& draw){auto& p=*impl_;HRESULT checked=p.Check();if(FAILED(checked))return checked;if(!p.frame_valid||unsigned(draw.volume)>2||unsigned(draw.element)>3)return p.Fail(E_INVALIDARG,"Invalid local draw or missing accumulator");
    if(draw.element==NativeWorldLocalDrawDX11::Translucent&&!p.ShadowColorSample())return p.Fail(E_UNEXPECTED,"Translucent source light has no color shadow atlas");
    p.BindTarget(!p.profile.fp16_blend,draw.depth_bounds.enabled);HRESULT hr=p.Constants(draw.constants,draw.depth_bounds,p.width,p.height);if(FAILED(hr))return hr;
    p.Resources(Dumb,nullptr,0,false,false,false,draw.depth_bounds.enabled);
    hr=p.State(4,false,draw.marker,1,255,3,1,2,0,false);if(FAILED(hr))return hr;p.DrawVolume(unsigned(draw.volume),true);
    hr=p.State(4,false,1,255,255,3,1,3,0,false);if(FAILED(hr))return hr;p.DrawVolume(unsigned(draw.volume),true);
    if(p.profile.nv_stencil){hr=OptimizeStencil(draw.marker,255,draw.depth_bounds);if(FAILED(hr))return hr;}
    Pixel ps=PointNone;if(draw.volume==NativeWorldLocalDrawDX11::Spot)ps=draw.element==NativeWorldLocalDrawDX11::Unshadowed?SpotNone:(draw.element==NativeWorldLocalDrawDX11::Normal?SpotNormal:SpotFull);
    else ps=draw.element==NativeWorldLocalDrawDX11::Unshadowed?PointNone:(draw.element==NativeWorldLocalDrawDX11::Translucent?PointTranslucent:PointShadow);
    p.Resources(ps,draw.projector,draw.continual_time,draw.element==NativeWorldLocalDrawDX11::Translucent,false,false,draw.depth_bounds.enabled);
    hr=p.State(8,false,draw.marker,255,0,1,1,2,15,p.profile.fp16_blend);if(FAILED(hr))return hr;p.DrawVolume(unsigned(draw.volume),false);
    if(!p.profile.fp16_blend){p.BindTarget(false,draw.depth_bounds.enabled);p.Resources(CopyP,nullptr,0,false,false,true,draw.depth_bounds.enabled);
        hr=p.State(8,false,draw.marker,255,0,1,1,2,15,false);if(FAILED(hr))return hr;p.DrawVolume(unsigned(draw.volume),false);}return S_OK;}
HRESULT NativeWorldLightingDX11::Reflected(const NativeWorldLocalDrawDX11& draw){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    if(!p.frame_valid)return p.Fail(E_UNEXPECTED,"Reflected light before BeginAccumulator");
    p.BindTarget(!p.profile.fp16_blend,draw.depth_bounds.enabled);
    hr=p.Constants(draw.constants,draw.depth_bounds,p.width,p.height);if(FAILED(hr))return hr;
    p.Resources(ReflectedPixel,nullptr,0,false,false,false,draw.depth_bounds.enabled);
    const unsigned cull=draw.near_intersect?2u:3u;
    hr=p.State(8,false,1,255,0,1,1,cull,15,p.profile.fp16_blend);if(FAILED(hr))return hr;p.DrawVolume(0,false);
    if(!p.profile.fp16_blend){p.BindTarget(false,draw.depth_bounds.enabled);p.Resources(CopyP,nullptr,0,false,false,true,draw.depth_bounds.enabled);
        hr=p.State(8,false,1,255,0,1,1,cull,15,false);if(FAILED(hr))return hr;p.DrawVolume(0,false);}
    return S_OK;
}
HRESULT NativeWorldLightingDX11::BeginTranslucentSun(){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    if(!p.created||!p.profile.translucent_shadows)return p.Fail(E_UNEXPECTED,"Translucent sun requires source -tsh profile");
    if(auto* target=p.Shadow(true).color.rtv){const float white[4]={1,1,1,1};p.device.BorrowedView().context->ClearRenderTargetView(target,white);}
    p.Changed();return S_OK;
}
HRESULT NativeWorldLightingDX11::BeginTranslucentSpot(std::uint32_t x,std::uint32_t y,std::uint32_t size,bool omni,NativeTextureDX11* projector,std::uint32_t time){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    if(!p.created||!p.profile.translucent_shadows||!size||x>p.profile.shadow_size||y>p.profile.shadow_size||size>p.profile.shadow_size-x||size>p.profile.shadow_size-y)
        return p.Fail(E_INVALIDARG,"Invalid translucent source atlas tile/profile");
    auto* ctx=p.device.BorrowedView().context;
    if(omni){if(p.local_shadow.color.rtv){ID3D11DeviceContext1* extended=nullptr;hr=ctx->QueryInterface(__uuidof(ID3D11DeviceContext1),reinterpret_cast<void**>(&extended));
            if(FAILED(hr))return p.Fail(hr,"Source rectangular color clear requires D3D11.1 ClearView");
            const float white[4]={1,1,1,1};const D3D11_RECT rect={LONG(x),LONG(y),LONG(x+size),LONG(y+size)};
            extended->ClearView(p.local_shadow.color.rtv,white,&rect,1);Release(extended);}
        p.Changed();return S_OK;}
    // SE_L_FILL is an actual source draw even with a NULL color target. Its TL
    // coordinates are absolute 0..size, not translated to the atlas tile.
    if(!projector)return p.Fail(E_INVALIDARG,"Spot shadow fill requires the source projector texture");
    unsigned cull=0;hr=p.geometry.CurrentSourceCull(cull);if(FAILED(hr))return hr;
    NativeWorldLightingConstantsDX11 constants={};NativeWorldDepthBoundsDX11 none;
    hr=p.Constants(constants,none,size,size,x,y);if(SUCCEEDED(hr))hr=p.State(8,false,~0u,0,0,1,1,cull,15,false);if(FAILED(hr))return hr;
    p.Resources(Copy,nullptr,0,false,false,false,false);
    ID3D11ShaderResourceView* texture=NativeWorldTextureViewDX11(p.core,projector,time);ctx->PSSetShaderResources(11,1,&texture);ctx->PSSetSamplers(11,1,&p.fill_sampler);
    ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    hr=p.Quad(.0000001f,false,false,false,size,size);p.Changed();return hr;
}
HRESULT NativeWorldLightingDX11::BeginOcclusionPhase(){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    const auto v=p.device.BorrowedView();const auto g=p.geometry.BorrowedTargets();
    if(!p.created||!v.color||!g.depth_target||!g.width||v.width!=g.width||v.height!=g.height)
        return p.Fail(E_UNEXPECTED,"Occlusion phase requires matching backbuffer/G-buffer dimensions");
    // Literal phase_occq: the output is HW.pBaseRT, not the light accumulator.
    // Shader dumb.vs and accum_mask.vs both return mul(m_WVP,P); reuse that
    // identical native vertex program. No draw/clear/ring allocation here.
    p.Unbind();auto* ctx=v.context;ctx->OMSetRenderTargets(1,&v.color,g.depth_target);
    D3D11_VIEWPORT vp={0,0,float(g.width),float(g.height),0,1};ctx->RSSetViewports(1,&vp);
    ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    p.Changed();hr=p.State(4,false,1,255,0,1,1,3,0,false);if(FAILED(hr))return hr;
    p.Resources(Dumb,nullptr,0,false,false,false,false);ctx->VSSetShader(p.mask_vs.shader,nullptr,0);return S_OK;}
HRESULT NativeWorldLightingDX11::DrawOcclusionVolume(const NativeWorldLocalDrawDX11& draw){auto& p=*impl_;
    if(unsigned(draw.volume)>2)return p.Fail(E_INVALIDARG,"Invalid occlusion volume");
    HRESULT hr=BeginOcclusionPhase();if(FAILED(hr))return hr;const auto g=p.geometry.BorrowedTargets();NativeWorldDepthBoundsDX11 none;
    hr=p.Constants(draw.constants,none,g.width,g.height);if(FAILED(hr))return hr;p.DrawVolume(unsigned(draw.volume),true);return S_OK;}
HRESULT NativeWorldLightingDX11::OptimizeStencil(std::uint32_t reference,std::uint32_t read_mask,const NativeWorldDepthBoundsDX11& bounds){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;
    if(!p.created||!p.width||read_mask>255)return p.Fail(E_INVALIDARG,"Stencil optimization requires targets and source mask");
    // No OMSetRenderTargets: source also runs over combine's two color targets.
    auto constants=p.old_light.source;hr=p.Constants(constants,bounds,p.width,p.height);if(SUCCEEDED(hr))hr=p.State(8,false,reference,read_mask,0,1,1,1,0,false);if(FAILED(hr))return hr;
    auto* context=p.device.BorrowedView().context;context->GSSetShader(nullptr,nullptr,0);context->HSSetShader(nullptr,nullptr,0);context->DSSetShader(nullptr,nullptr,0);context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    p.Resources(Dumb,nullptr,0,false,false,false,bounds.enabled);hr=p.Quad(.0000001f,false,false,true);p.Changed();return hr;}
HRESULT NativeWorldLightingDX11::ClearShadowDepth(const std::int32_t* rect,bool sun){auto& p=*impl_;HRESULT hr=p.Check();if(FAILED(hr))return hr;auto& map=p.Shadow(sun);const auto size=sun?p.profile.sun_shadow_size:p.profile.shadow_size;if(!map.depth)return E_UNEXPECTED;
    auto* ctx=p.device.BorrowedView().context;p.Unbind();p.Changed();if(!rect){ctx->ClearDepthStencilView(map.depth,D3D11_CLEAR_DEPTH,1,0);return S_OK;}
    if(rect[0]<0||rect[1]<0||rect[2]<rect[0]||rect[3]<rect[1]||unsigned(rect[2])>size||unsigned(rect[3])>size)return p.Fail(E_INVALIDARG,"Source shadow clear rectangle outside atlas");
    D3D11_VIEWPORT vp={0,0,float(size),float(size),0,1};D3D11_RECT box={rect[0],rect[1],rect[2],rect[3]};
    ctx->OMSetRenderTargets(0,nullptr,map.depth);ctx->RSSetViewports(1,&vp);ctx->RSSetScissorRects(1,&box);hr=p.State(8,true,~0u,0,0,1,1,1,0,false,true);
    if(FAILED(hr))return hr;ctx->IASetInputLayout(nullptr);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(p.clear_vs,nullptr,0);ctx->PSSetShader(nullptr,nullptr,0);
    ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);ctx->Draw(3,0);p.Changed();return S_OK;}
const char* NativeWorldLightingDX11::LastDiagnostic()const{return impl_->error.c_str();}
