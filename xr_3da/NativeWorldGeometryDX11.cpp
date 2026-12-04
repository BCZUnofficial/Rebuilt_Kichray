#include "NativeCPUAllocation.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeWorldGeometryDX11.h"
#include "NativeWaterDirectViewDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeWorldShaderTextDX11.h"
#include "NativeWorldShaderSourcesDX11.h"
#include "NativeWorldSamplerMetadataDX11.h"
#include "NativeWorldConstantMetadataDX11.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

ID3D11ShaderResourceView* NativeWorldTextureViewDX11(NativeRenderResourcesDX11&, NativeTextureDX11*, std::uint32_t);
void NativeWorldInvalidateCoreDX11(NativeRenderResourcesDX11&);
void NativeWorldSetAnisotropyDX11(NativeRenderResourcesDX11&,std::uint32_t);

namespace
{
// Reserved only by the native water pixel programs. SoC water material stages
// still resolve through the original sampler metadata.
constexpr unsigned WaterDirectSlot=12, WaterDirectConstants=3;
constexpr unsigned WaterDepthSlot=14, WaterPositionSlot=15;
constexpr unsigned WaterReflectionSlot=8, WaterExposureSlot=9;
constexpr unsigned WaterShoreSlot=13, WaterShoreConstants=2;
constexpr unsigned WaterSurfaceLightConstants=4;
constexpr unsigned WaterSceneMask=(1u<<WaterDepthSlot)|(1u<<WaterPositionSlot);

template<class T> void Release(T*& p) { if (p) p->Release(); p=nullptr; }
float SourceAlphaTestMode(ID3D11RenderTargetView* color)
{
    // Private raster.z modes measured against the selected SoC hardware.
    // Source NULL shadow RT and UNORM use 12 fractional comparison bits;
    // real FP16 color uses the particle _pp comparison path. Zero is direct.
    const float source_unorm_alpha=4096.0f,source_float16_alpha=-1.0f;
    if(!color)return source_unorm_alpha;
    D3D11_RENDER_TARGET_VIEW_DESC desc={};color->GetDesc(&desc);
    if(desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM||desc.Format==DXGI_FORMAT_B8G8R8A8_UNORM||desc.Format==DXGI_FORMAT_B8G8R8X8_UNORM)return source_unorm_alpha;
    return desc.Format==DXGI_FORMAT_R16G16B16A16_FLOAT?source_float16_alpha:0.0f;
}
struct Target
{
    ID3D11Texture2D* texture=nullptr;
    ID3D11RenderTargetView* rtv=nullptr;
    ID3D11ShaderResourceView* srv=nullptr;
    void Clear() { Release(srv); Release(rtv); Release(texture); }
};
bool FindSource(std::string name)
{
    std::replace(name.begin(),name.end(),'\\','/');
    for(const char* file:native_world_shader_names)if(name==file)return true;
    return false;
}
DXGI_FORMAT Format(NativeWorldVertexTypeDX11 t)
{
    static const DXGI_FORMAT formats[]={DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R32G32_FLOAT,DXGI_FORMAT_R32G32B32_FLOAT,DXGI_FORMAT_R32G32B32A32_FLOAT,
        DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UINT,DXGI_FORMAT_R16G16_SINT,DXGI_FORMAT_R16G16B16A16_SINT,
        DXGI_FORMAT_R8G8B8A8_UNORM,DXGI_FORMAT_R16G16_SNORM,DXGI_FORMAT_R16G16B16A16_SNORM,DXGI_FORMAT_R16G16_UNORM,
        DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R16G16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT};
    const auto index=static_cast<unsigned>(t);
    return index<sizeof(formats)/sizeof(formats[0])?formats[index]:DXGI_FORMAT_UNKNOWN;
}
unsigned ElementBytes(NativeWorldVertexTypeDX11 t)
{
    static const unsigned sizes[]={4,8,12,16,4,4,4,8,4,4,8,4,8,4,4,4,8};
    const auto index=static_cast<unsigned>(t);
    return index<sizeof(sizes)/sizeof(sizes[0])?sizes[index]:0;
}
std::string LayoutKey(const NativeWorldVertexLayoutDX11& layout)
{
    std::string key=std::to_string(layout.stride);
    for (unsigned i=0;i<layout.element_count;++i) {
        const auto& e=layout.elements[i];
        key+=':'+std::to_string(e.offset)+','+std::to_string(unsigned(e.type))+','+
            std::to_string(unsigned(e.semantic))+','+std::to_string(e.semantic_index);
    }
    return key;
}
bool ValidState(const NativeWorldPassStateDX11& s)
{
    return s.depth_function>=1&&s.depth_function<=8 && s.alpha_function>=1&&s.alpha_function<=8 &&
        s.source_blend>=1&&s.source_blend<=11 && s.destination_blend>=1&&s.destination_blend<=11 &&
        s.blend_operation>=1&&s.blend_operation<=5 && s.alpha_reference<=255 && s.cull>=1&&s.cull<=3 && s.color_write_mask<=15;
}
bool ValidLayout(const NativeWorldVertexLayoutDX11& layout)
{
    if(!layout.stride||!layout.elements||!layout.element_count||layout.element_count>32)return false;
    std::set<std::pair<unsigned,unsigned>> semantics;
    for(unsigned i=0;i<layout.element_count;++i){const auto& e=layout.elements[i];
        if(!ElementBytes(e.type)||unsigned(e.offset)+ElementBytes(e.type)>layout.stride||!native_world_shader::Semantic(e.semantic)||
            !semantics.emplace(unsigned(e.semantic),e.semantic_index).second)return false;}
    return true;
}
}

struct NativeWorldVertexStorageDX11
{
    ID3D11Buffer* buffer=nullptr;
    ID3D11DeviceContext* mapped_context=nullptr;
    NativeWorldVertexBufferDX11* mapped_view=nullptr;
    void Unmap(){if(mapped_context)mapped_context->Unmap(buffer,0);Release(mapped_context);mapped_view=nullptr;}
    ~NativeWorldVertexStorageDX11(){Unmap();Release(buffer);}
};
struct NativeWorldVertexBufferDX11
{
    void* owner=nullptr;
    ID3D11Buffer* buffer=nullptr; // Borrowed alias of storage->buffer, used by IA cache.
    std::shared_ptr<NativeWorldVertexStorageDX11> storage;
    std::vector<NativeWorldVertexElementDX11> elements;
    unsigned stride=0,count=0,bytes=0;
    bool dynamic=false;
    std::string key;
    NativeWorldVertexLayoutDX11 Layout() const { return {elements.data(),static_cast<unsigned>(elements.size()),stride}; }
    ~NativeWorldVertexBufferDX11() { if(storage&&storage->mapped_view==this)storage->Unmap(); }
};
struct NativeWorldIndexBufferDX11
{
    void* owner=nullptr;
    ID3D11Buffer* buffer=nullptr;
    unsigned count=0;
    ~NativeWorldIndexBufferDX11() { Release(buffer); }
};
struct NativeWorldVertexProgramDX11
{
    ID3D11VertexShader* shader=nullptr;
    ID3DBlob* code=nullptr;
    ~NativeWorldVertexProgramDX11() { Release(code); Release(shader); }
};
struct NativeWorldLayoutDX11
{
    ID3D11InputLayout* layout=nullptr;
    ~NativeWorldLayoutDX11() { Release(layout); }
};
struct NativeWorldPixelProgramDX11
{
    ID3D11PixelShader* shader=nullptr;
    bool uses_surface_light=false;
    unsigned texture_mask=0,sampler_mask=0;
    ~NativeWorldPixelProgramDX11() { Release(shader); }
};
struct NativeWorldProgramDX11
{
    void* owner=nullptr;
    std::string layout_key;
    ID3D11VertexShader* vs=nullptr;
    ID3D11PixelShader* ps=nullptr;
    ID3D11InputLayout* layout=nullptr;
    std::shared_ptr<NativeWorldVertexProgramDX11> vertex_program;
    std::shared_ptr<NativeWorldPixelProgramDX11> pixel_program;
    std::shared_ptr<NativeWorldLayoutDX11> input_layout;
    ID3D11DepthStencilState* depth=nullptr;
    ID3D11BlendState* blend=nullptr;
    ID3D11RasterizerState* raster=nullptr;
    NativeWorldSamplerDX11 samplers[16]={};
    NativeWorldSkinDX11 skin=NativeWorldSkinDX11::Software;
    bool model=false,terrain=false;
    bool shadow=false;
    bool opaque_sun_caster=false;
    bool particle_alpha=false;
    bool soft_water=false;
    bool uses_shore_map=false, uses_direct_map=false, uses_rain_map=false;
    bool water_color=false;
    ID3D11RasterizerState* shadow_rasters[2][4]={}; // [near sun bias][source cull]
    ID3D11BlendState* shadow_blends[16]={};
    std::map<std::array<unsigned,8>,ID3D11DepthStencilState*> phase_depths;
    bool detail_parameters=false;
    unsigned texture_mask=0,sampler_mask=0;
    const NativeWorldSamplerMetadataDX11* source_samplers=nullptr;
    ID3D11SamplerState* resolved_samplers[16]={}; // Borrowed from the owner's cache.
    unsigned sampler_anisotropy=0,sampler_bias=0;
    bool samplers_ready=false;
    ~NativeWorldProgramDX11() { for(auto& group:shadow_rasters)for(auto& state:group)Release(state);for(auto& s:shadow_blends)Release(s);for(auto& s:phase_depths)Release(s.second);Release(raster); Release(blend); Release(depth); }
};

struct NativeWorldGeometryDX11::Impl
{
    NativeDeviceDX11& device;
    NativeRenderResourcesDX11& core;
    std::string error;
    std::uint64_t generation=0;
    unsigned width=0,height=0,anisotropy=1;
    float mip_bias=0;
    bool scene=false;
    bool rain_classification=false;
    bool shadow=false,surface=false,cull_override=false;

    // Frozen until EndShadowPass. Retain the immutable resources explicitly:
    // a source visual can relinquish its binding after draw submission.
    struct SunContactDraw
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> vertices, indices;
        Microsoft::WRL::ComPtr<ID3D11InputLayout> layout;
        Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_shader;
        UINT stride=0, count=0, first=0, constants_index=0;
        INT base=0;
        D3D11_PRIMITIVE_TOPOLOGY topology=D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    };
    ID3D11DepthStencilView* sun_contact_depth=nullptr;
    SunContactRegion sun_contact_region={};
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> sun_contact_raster;
    Microsoft::WRL::ComPtr<ID3D11GeometryShader> sun_contact_gs;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> sun_contact_ps;
    std::vector<SunContactDraw> sun_contact_draws;
    std::vector<NativeWorldConstantsDX11> sun_contact_constants;

    bool water_scene_available=false, water_depth_bound=false;
    unsigned explicit_cull=3;
    ShadowPass target_pass;
    Stencil surface_stencil;
    NativeWorldAlbedoDX11 profile=NativeWorldAlbedoDX11::MixedRGBA8;
    Target position,normal,albedo,temporary,object_wetness;
    ID3D11Texture2D* depth_texture=nullptr;
    ID3D11DepthStencilView* depth_target=nullptr;
    ID3D11RenderTargetView* hud_hbao_target=nullptr;
    ID3D11DepthStencilView* depth_read_only=nullptr;
    ID3D11ShaderResourceView* depth_srv=nullptr,*stencil_srv=nullptr;
    NativeWaterDirectViewDX11 water_direct;
    ID3D11ShaderResourceView *reflection_scene=nullptr, *reflection_exposure=nullptr;
    WaterRainView water_rain;
    ID3D11ShaderResourceView* shore_map=nullptr;
    ID3D11Buffer* shore_transform=nullptr;
    ID3D11VertexShader* classification_vs=nullptr;
    ID3D11DepthStencilState* classification_depth=nullptr;
    ID3D11RasterizerState* classification_raster=nullptr;
    ID3D11Buffer* constants=nullptr;
    ID3D11Buffer* bones=nullptr;
    ID3D11Buffer* water_surface_light=nullptr;
    NativeWaterSurfaceLightSourceDX11 water_light_source={};
    NativeWaterSurfaceLightSourceDX11::Key water_light_key={};
    bool water_light_valid=false, water_light_pass=false, water_light_bound=false;
    ID3D11VertexShader* copy_vs=nullptr;
    ID3D11PixelShader* copy_ps=nullptr;
    ID3D11DepthStencilState* copy_depth=nullptr;
    ID3D11BlendState* copy_blend=nullptr;
    ID3D11RasterizerState* copy_raster=nullptr;
    std::set<NativeWorldVertexBufferDX11*> vertices;
    std::set<NativeWorldIndexBufferDX11*> indices;
    std::set<NativeWorldProgramDX11*> programs;
    std::map<std::array<unsigned,8>,ID3D11SamplerState*> sampler_cache;
    std::map<std::string,ID3D11RasterizerState*> source_cull_cache;
    std::map<std::string,std::weak_ptr<NativeWorldVertexProgramDX11>> vertex_programs;
    std::map<std::string,std::weak_ptr<NativeWorldPixelProgramDX11>> pixel_programs;
    std::map<std::string,std::weak_ptr<NativeWorldLayoutDX11>> input_layouts;
    SubmissionStats stats;
    NativeWorldConstantsDX11 uploaded_constants={};
    std::array<float,234*4> uploaded_bones={};
    bool constants_valid=false;
    unsigned bone_valid_rows=0;
    float minimum_depth=0,maximum_depth=1,surface_alpha_precision=0;
    struct Bindings
    {
        bool valid=false,targets=false;
        ID3D11Buffer* vertex=nullptr;
        ID3D11Buffer* index=nullptr;
        unsigned stride=0;
        D3D11_PRIMITIVE_TOPOLOGY topology=D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        ID3D11InputLayout* layout=nullptr;
        ID3D11VertexShader* vs=nullptr;
        ID3D11PixelShader* ps=nullptr;
        ID3D11DepthStencilState* depth=nullptr;
        unsigned stencil_reference=0;
        ID3D11BlendState* blend=nullptr;
        ID3D11RasterizerState* raster=nullptr;
        ID3D11ShaderResourceView* textures[16]={};
        ID3D11Buffer* water_direct_constants=nullptr;
        ID3D11Buffer* water_rain_projection=nullptr;
        ID3D11Buffer* shore_transform=nullptr;
        ID3D11SamplerState* samplers[16]={};
        ID3D11Buffer* water_surface_light=nullptr;
    } bound;
    explicit Impl(NativeDeviceDX11& d,NativeRenderResourcesDX11& c):device(d),core(c) {}
    ~Impl()
    {
        for (auto* p:programs) delete p;
        for (auto* p:vertices) delete p;
        for (auto* p:indices) delete p;
        for (auto& s:sampler_cache) Release(s.second);
        for (auto& s:source_cull_cache) Release(s.second);
        ClearTargets(); Release(shore_map); Release(shore_transform); Release(constants); Release(bones); Release(copy_vs); Release(copy_ps);
        Release(copy_depth); Release(copy_blend); Release(copy_raster);
        Release(classification_vs); Release(classification_depth); Release(classification_raster);
        Release(water_surface_light);
    }
    HRESULT Fail(HRESULT hr,const char* message) { error=message; return hr; }
    void InvalidateBindings() { bound=Bindings(); }
    void BindWaterDepth(bool read_only)
    {
        if(water_depth_bound==read_only)return;
        auto* ctx=device.BorrowedView().context;
        if(!read_only){
            // Remove the alias before restoring the writable DSV. The next
            // material may legitimately use these same slots for its textures.
            ID3D11ShaderResourceView* empty[2]={};
            ctx->PSSetShaderResources(WaterDepthSlot,2,empty); ++stats.resource_binds;
            bound.textures[WaterDepthSlot]=bound.textures[WaterPositionSlot]=nullptr;
        }
        ctx->OMSetRenderTargets(3,target_pass.colors,read_only?depth_read_only:target_pass.depth);
        ++stats.target_binds;
        water_depth_bound=read_only;
    }
    void BindTargets()
    {
        auto* ctx=device.BorrowedView().context;
        // Also remove any external SRV alias before restoring MRT ownership.
        ID3D11ShaderResourceView* empty[16]={}; ctx->PSSetShaderResources(0,16,empty); ++stats.resource_binds;
        ID3D11RenderTargetView* targets[]={position.rtv,normal.rtv,profile==NativeWorldAlbedoDX11::TransferRGBA8?temporary.rtv:albedo.rtv,
            rain_classification ? object_wetness.rtv : nullptr, hud_hbao_target};
        if(shadow||surface)ctx->OMSetRenderTargets(3,target_pass.colors,target_pass.depth);
        else ctx->OMSetRenderTargets(hud_hbao_target ? 5 : (rain_classification ? 4 : 3),targets,depth_target); ++stats.target_binds;
        water_depth_bound=false;
        const D3D11_VIEWPORT vp={(shadow||surface)?float(target_pass.x):0,(shadow||surface)?float(target_pass.y):0,
            float((shadow||surface)?target_pass.width:width),float((shadow||surface)?target_pass.height:height),minimum_depth,maximum_depth};
        ctx->RSSetViewports(1,&vp); ++stats.viewport_binds;
        bound.targets=true;
    }
    HRESULT PrepareSunContactEdges(ID3D11Device* dev)
    {
        Microsoft::WRL::ComPtr<ID3DBlob> code;
        if (!sun_contact_gs) {
            HRESULT hr=Compile("#include \"native/sun_contact_edge.gs\"\n","gs_5_0",code.GetAddressOf());
            if (FAILED(hr)) return hr;
            hr=dev->CreateGeometryShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,sun_contact_gs.GetAddressOf());
            if (FAILED(hr)) return hr;
        }
        if (!sun_contact_ps) {
            HRESULT hr=Compile("#include \"native/sun_contact_edge.ps\"\n","ps_5_0",code.ReleaseAndGetAddressOf());
            if (FAILED(hr)) return hr;
            return dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,sun_contact_ps.GetAddressOf());
        }
        return S_OK;
    }

    HRESULT DrawSunContact()
    {
        if (sun_contact_draws.empty()) return S_OK;
        const auto view=device.BorrowedView();
        if (!sun_contact_raster) {
            D3D11_RASTERIZER_DESC desc={};
            desc.FillMode=D3D11_FILL_SOLID;
            desc.CullMode=D3D11_CULL_NONE;
            desc.DepthClipEnable=TRUE;
            desc.ScissorEnable=TRUE;
            const HRESULT hr=view.device->CreateRasterizerState(&desc,sun_contact_raster.GetAddressOf());
            if (FAILED(hr)) return hr;
        }
        auto* ctx=view.context;
        // The near cascade owns one fixed viewport. The receiver footprint
        // trims pixel work without discarding offscreen/upstream blockers.
        // The near contact footprint occupies only part of the cascade.
        // The viewport and receiver shader share this light-space transform.
        const auto& region=sun_contact_region;
        const D3D11_VIEWPORT viewport={region.offset_x,region.offset_y,
            float(target_pass.width)*region.zoom,float(target_pass.height)*region.zoom,0.f,1.f};
        const RECT& rect=region.bounds;
        ctx->RSSetViewports(1,&viewport);
        ctx->RSSetScissorRects(1,&rect);
        ctx->RSSetState(sun_contact_raster.Get());
        ctx->OMSetRenderTargets(region.edges ? 1 : 0,region.edges ? &region.edges : nullptr,sun_contact_depth);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->GSSetShader(region.edges ? sun_contact_gs.Get() : nullptr,nullptr,0);
        ctx->HSSetShader(nullptr,nullptr,0);
        ctx->DSSetShader(nullptr,nullptr,0);
        ctx->PSSetShader(region.edges ? sun_contact_ps.Get() : nullptr,nullptr,0);
        ctx->VSSetConstantBuffers(0,1,&constants);
        constants_valid=false;
        const SunContactDraw* previous=nullptr;
        for (const SunContactDraw& draw:sun_contact_draws) {
            if (!previous || previous->constants_index!=draw.constants_index) {
                D3D11_MAPPED_SUBRESOURCE mapped={};
                const HRESULT hr=ctx->Map(constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
                if (FAILED(hr)) return hr;
                std::memcpy(mapped.pData,&sun_contact_constants[draw.constants_index],sizeof(NativeWorldConstantsDX11));
                ctx->Unmap(constants,0);
            }
            if (!previous || previous->vertices.Get()!=draw.vertices.Get() || previous->stride!=draw.stride) {
                const UINT offset=0;
                ctx->IASetVertexBuffers(0,1,draw.vertices.GetAddressOf(),&draw.stride,&offset);
            }
            if (draw.indices && (!previous || previous->indices.Get()!=draw.indices.Get()))
                ctx->IASetIndexBuffer(draw.indices.Get(),DXGI_FORMAT_R16_UINT,0);
            if (!previous || previous->layout.Get()!=draw.layout.Get())
                ctx->IASetInputLayout(draw.layout.Get());
            if (!previous || previous->vertex_shader.Get()!=draw.vertex_shader.Get())
                ctx->VSSetShader(draw.vertex_shader.Get(),nullptr,0);
            if (!previous || previous->topology!=draw.topology)
                ctx->IASetPrimitiveTopology(draw.topology);
            if (draw.indices) ctx->DrawIndexed(draw.count,draw.first,draw.base);
            else ctx->Draw(draw.count,draw.first);
            previous=&draw;
        }
        stats.draws+=sun_contact_draws.size();
        return S_OK;
    }
    void ClearSunContact()
    {
        sun_contact_draws.clear();
        sun_contact_constants.clear();
        sun_contact_depth=nullptr;
    }
    HRESULT Check()
    {
        const auto v=device.BorrowedView();
        if (!v.device||!v.context) return Fail(DXGI_ERROR_DEVICE_REMOVED,"World GPU requires an available native device");
        if (generation&&generation!=v.device_generation) return Fail(DXGI_ERROR_DEVICE_REMOVED,"World resources belong to a previous device generation");
        generation=v.device_generation;
        return S_OK;
    }
    void ClearTargets()
    {
        ClearSunContact();
        water_direct={};
        hud_hbao_target=nullptr;
        water_light_valid=false;
        water_light_pass=false;
        InvalidateBindings(); constants_valid=false; bone_valid_rows=0;
        const auto v=device.BorrowedView();
        if (v.context) {
            if(water_light_bound){
                ID3D11Buffer* empty_buffer=nullptr;
                v.context->PSSetConstantBuffers(WaterSurfaceLightConstants,1,&empty_buffer);
            }
            ID3D11ShaderResourceView* empty[16]={};
            v.context->PSSetShaderResources(0,16,empty);
            v.context->OMSetRenderTargets(0,nullptr,nullptr);
            NativeWorldInvalidateCoreDX11(core);
        }
        position.Clear(); normal.Clear(); albedo.Clear(); temporary.Clear(); object_wetness.Clear();
        water_light_bound=false;
        Release(stencil_srv); Release(depth_srv); Release(depth_read_only); Release(depth_target); Release(depth_texture);
        water_scene_available=water_depth_bound=false;
        rain_classification=false;
        width=height=0; scene=false;shadow=surface=false;target_pass=ShadowPass();
    }
    HRESULT ClassificationProgram()
    {
        if(classification_vs&&classification_depth&&classification_raster)return S_OK;
        Release(classification_vs);Release(classification_depth);Release(classification_raster);
        auto* dev=device.BorrowedView().device;ID3DBlob* code=nullptr;
        HRESULT hr=Compile("#include \"native/copy.vs\"\n","vs_5_0",&code);
        if(SUCCEEDED(hr))hr=dev->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&classification_vs);
        Release(code);if(FAILED(hr))return hr;
        D3D11_DEPTH_STENCIL_DESC ds={};ds.DepthFunc=D3D11_COMPARISON_ALWAYS;ds.StencilEnable=TRUE;
        ds.StencilReadMask=1;ds.StencilWriteMask=255;
        ds.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_REPLACE,D3D11_COMPARISON_EQUAL};ds.BackFace=ds.FrontFace;
        hr=dev->CreateDepthStencilState(&ds,&classification_depth);
        D3D11_RASTERIZER_DESC rs={};rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
        if(SUCCEEDED(hr))hr=dev->CreateRasterizerState(&rs,&classification_raster);
        return hr;
    }
    HRESULT TargetCreate(Target& t,DXGI_FORMAT format)
    {
        D3D11_TEXTURE2D_DESC d={}; d.Width=width; d.Height=height; d.MipLevels=d.ArraySize=1;
        d.Format=format; d.SampleDesc.Count=1; d.Usage=D3D11_USAGE_DEFAULT;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        auto* dev=device.BorrowedView().device;
        HRESULT hr=dev->CreateTexture2D(&d,nullptr,&t.texture); if (FAILED(hr)) return hr;
        hr=dev->CreateRenderTargetView(t.texture,nullptr,&t.rtv); if (FAILED(hr)) return hr;
        return dev->CreateShaderResourceView(t.texture,nullptr,&t.srv);
    }
    HRESULT BindWaterSurfaceLight()
    {
        auto view=device.BorrowedView();
        const auto key=water_light_source.key();
        if(!water_light_valid || key.frame!=water_light_key.frame || key.view_owner!=water_light_key.view_owner) {
            if(!water_surface_light) {
                D3D11_BUFFER_DESC desc={};
                desc.ByteWidth=sizeof(NativeWaterSurfaceLightDX11);
                desc.Usage=D3D11_USAGE_DYNAMIC;
                desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
                HRESULT hr=view.device->CreateBuffer(&desc,nullptr,&water_surface_light);
                if(FAILED(hr))return Fail(hr,"Create water lighting buffer");
            }
            NativeWaterSurfaceLightDX11 light={};
            water_light_source.read(light);
            if(water_light_source.steps) water_light_source.steps->Write(key.time,light.steps);
            if (water_light_source.rain_epoch) light.sky_rotation[2]=float(*water_light_source.rain_epoch);
            if (water_light_source.weather && water_light_source.wave_phase) {
                std::memcpy(light.weather,water_light_source.weather,sizeof(light.weather));
                std::memcpy(light.wave_phase,water_light_source.wave_phase,sizeof(light.wave_phase));
            }
            D3D11_MAPPED_SUBRESOURCE mapped={};
            HRESULT hr=view.context->Map(water_surface_light,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
            if(FAILED(hr))return Fail(hr,"Upload water lighting");
            std::memcpy(mapped.pData,&light,sizeof(light));
            view.context->Unmap(water_surface_light,0);
            water_light_key=key;
            water_light_valid=true;
            ++stats.constant_uploads;
        }
        view.context->PSSetConstantBuffers(WaterSurfaceLightConstants,1,&water_surface_light);
        bound.water_surface_light=water_surface_light;
        water_light_bound=true;
        ++stats.constant_buffer_binds;
        return S_OK;
    }
    HRESULT ConstantBuffers()
    {
        if (constants&&bones) return S_OK;
        auto* dev=device.BorrowedView().device;
        D3D11_BUFFER_DESC d={}; d.Usage=D3D11_USAGE_DYNAMIC; d.BindFlags=D3D11_BIND_CONSTANT_BUFFER; d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        d.ByteWidth=sizeof(NativeWorldConstantsDX11);
        HRESULT hr=S_OK;
        if (!constants) hr=dev->CreateBuffer(&d,nullptr,&constants);
        if (FAILED(hr)) return hr;
        d.ByteWidth=234*16;
        if (!bones) hr=dev->CreateBuffer(&d,nullptr,&bones);
        return hr;
    }
    HRESULT Compile(const std::string& source,const char* model,ID3DBlob** blob)
    {
        ++stats.shader_compiles;
        return NativeCompileShaderDX11(source,"world","SoC native world",nullptr,"main",model,
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,blob,error);
    }

    HRESULT Sampler(const NativeWorldSamplerDX11& s,ID3D11SamplerState*& result)
    {
        unsigned bias=0; std::memcpy(&bias,&mip_bias,4);
        const std::array<unsigned,8> key={s.address_u,s.address_v,s.address_w,s.min_filter,s.mip_filter,s.mag_filter,anisotropy,bias};
        auto found=sampler_cache.find(key); if (found!=sampler_cache.end()) { result=found->second; return S_OK; }
        if (s.address_u<1||s.address_u>5||s.address_v<1||s.address_v>5||s.address_w<1||s.address_w>5||
            s.min_filter<1||s.min_filter>3||s.mag_filter<1||s.mag_filter>3||s.mip_filter>2)
            return Fail(E_INVALIDARG,"Unsupported source sampler state");
        D3D11_SAMPLER_DESC d={};
        d.AddressU=static_cast<D3D11_TEXTURE_ADDRESS_MODE>(s.address_u);
        d.AddressV=static_cast<D3D11_TEXTURE_ADDRESS_MODE>(s.address_v);
        d.AddressW=static_cast<D3D11_TEXTURE_ADDRESS_MODE>(s.address_w);
        if (s.min_filter==3||s.mag_filter==3) d.Filter=D3D11_FILTER_ANISOTROPIC;
        else d.Filter=static_cast<D3D11_FILTER>((s.min_filter==2?0x10:0)|(s.mag_filter==2?0x4:0)|(s.mip_filter==2?0x1:0));
        d.MaxAnisotropy=anisotropy; d.MipLODBias=mip_bias; d.ComparisonFunc=D3D11_COMPARISON_NEVER;
        d.MinLOD=0; d.MaxLOD=s.mip_filter==0?0:D3D11_FLOAT32_MAX;
        HRESULT hr=device.BorrowedView().device->CreateSamplerState(&d,&result);
        if (SUCCEEDED(hr)) sampler_cache.emplace(key,result);
        return hr;
    }
    HRESULT CopyProgram()
    {
        if (copy_vs&&copy_ps&&copy_depth&&copy_blend&&copy_raster) return S_OK;
        // A previous failed attempt may have created only a prefix.
        Release(copy_vs); Release(copy_ps); Release(copy_depth); Release(copy_blend); Release(copy_raster);
        auto* dev=device.BorrowedView().device;
        const char* vs="#include \"native/copy.vs\"\n";
        const char* ps="#include \"native/copy.ps\"\n";
        ID3DBlob* b=nullptr; HRESULT hr=Compile(vs,"vs_5_0",&b);
        if (SUCCEEDED(hr)) hr=dev->CreateVertexShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&copy_vs);
        Release(b); if (FAILED(hr)) return hr;
        hr=Compile(ps,"ps_5_0",&b);
        if (SUCCEEDED(hr)) hr=dev->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&copy_ps);
        Release(b); if (FAILED(hr)) return hr;
        D3D11_DEPTH_STENCIL_DESC ds={}; ds.DepthFunc=D3D11_COMPARISON_ALWAYS; ds.StencilEnable=TRUE;
        ds.StencilReadMask=255; ds.StencilWriteMask=0;
        ds.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_COMPARISON_LESS_EQUAL}; ds.BackFace=ds.FrontFace;
        hr=dev->CreateDepthStencilState(&ds,&copy_depth); if (FAILED(hr)) return hr;
        D3D11_BLEND_DESC bs={}; auto& blend=bs.RenderTarget[0]; blend.RenderTargetWriteMask=15;
        blend.SrcBlend=blend.SrcBlendAlpha=D3D11_BLEND_ONE;
        blend.DestBlend=blend.DestBlendAlpha=D3D11_BLEND_ZERO;
        blend.BlendOp=blend.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        hr=dev->CreateBlendState(&bs,&copy_blend); if (FAILED(hr)) return hr;
        D3D11_RASTERIZER_DESC rs={}; rs.FillMode=D3D11_FILL_SOLID; rs.CullMode=D3D11_CULL_NONE; rs.DepthClipEnable=TRUE;
        return dev->CreateRasterizerState(&rs,&copy_raster);
    }
};

NativeWorldGeometryDX11::NativeWorldGeometryDX11(NativeDeviceDX11& d,NativeRenderResourcesDX11& c):impl_(new Impl(d,c)) {}
NativeWorldVertexLayoutDX11 NativeWorldLodLayoutDX11()
{
    using T=NativeWorldVertexTypeDX11; using S=NativeWorldSemanticDX11;
    static const NativeWorldVertexElementDX11 elements[]={{0,T::Float3,S::Position,0},{12,T::Float3,S::Position,1},
        {24,T::Float3,S::Normal,0},{36,T::Float3,S::Normal,1},{48,T::ColorBGRA8,S::Color,0},
        {52,T::Float2,S::Texcoord,0},{60,T::Float2,S::Texcoord,1},{68,T::ColorBGRA8,S::Texcoord,2},{72,T::ColorBGRA8,S::Texcoord,3}};
    return {elements,9,76};
}
NativeWorldGeometryDX11::~NativeWorldGeometryDX11() { delete impl_; }
void NativeWorldGeometryDX11::SetWaterReflectionSource(ID3D11ShaderResourceView* scene, ID3D11ShaderResourceView* exposure)
{
    impl_->reflection_scene=scene;
    impl_->reflection_exposure=exposure;
}
void NativeWorldGeometryDX11::SetWaterDirectView(const NativeWaterDirectViewDX11& view)
{
    // Drop the previous read binding before its owner writes the shadow map again.
    if (impl_->water_direct.depth && impl_->water_direct.depth != view.depth) {
        if (auto* ctx=impl_->device.BorrowedView().context) {
            ID3D11ShaderResourceView* empty=nullptr;
            ctx->PSSetShaderResources(WaterDirectSlot,1,&empty);
            ID3D11SamplerState* empty_sampler=nullptr;
            ctx->PSSetSamplers(WaterDirectSlot,1,&empty_sampler);
            ID3D11Buffer* empty_buffer=nullptr;
            ctx->PSSetConstantBuffers(WaterDirectConstants,1,&empty_buffer);
        }
        impl_->bound.textures[WaterDirectSlot]=nullptr;
        impl_->bound.samplers[WaterDirectSlot]=nullptr;
        impl_->bound.water_direct_constants=nullptr;
    }
    impl_->water_direct=view;
}
void NativeWorldGeometryDX11::SetWaterRainView(WaterRainView view)
{
    if (impl_->water_rain.depth && impl_->water_rain.depth!=view.depth) {
        if (auto* ctx=impl_->device.BorrowedView().context) {
            ID3D11ShaderResourceView* noDepth=nullptr;
            ID3D11SamplerState* noSampler=nullptr;
            ID3D11Buffer* noProjection=nullptr;
            ctx->VSSetShaderResources(WaterRainView::ForwardSlot,1,&noDepth);
            ctx->PSSetShaderResources(WaterRainView::ForwardSlot,1,&noDepth);
            ctx->PSSetShaderResources(WaterRainView::LightingSlot,1,&noDepth);
            ctx->VSSetSamplers(WaterRainView::SamplerSlot,1,&noSampler);
            ctx->PSSetSamplers(WaterRainView::SamplerSlot,1,&noSampler);
            ctx->VSSetConstantBuffers(WaterRainView::ConstantsSlot,1,&noProjection);
            ctx->PSSetConstantBuffers(WaterRainView::ConstantsSlot,1,&noProjection);
        }
        impl_->bound.textures[WaterRainView::ForwardSlot]=nullptr;
        impl_->bound.samplers[WaterRainView::SamplerSlot]=nullptr;
        impl_->bound.water_rain_projection=nullptr;
    }
    impl_->water_rain=view;
}
NativeWorldGeometryDX11::WaterRainView NativeWorldGeometryDX11::BorrowedWaterRainView() const
{
    return impl_->water_rain;
}
NativeWorldGeometryDX11::ShoreMapView NativeWorldGeometryDX11::BorrowedLevelShoreMap() const
{
    return {impl_->shore_map,impl_->shore_transform};
}
void NativeWorldGeometryDX11::ReleaseLevelShoreMap()
{
    if(!impl_->shore_map && !impl_->shore_transform) return;
    auto* ctx=impl_->device.BorrowedView().context;
    if(ctx){
        ID3D11ShaderResourceView* empty=nullptr;
        ID3D11Buffer* empty_buffer=nullptr;
        ctx->PSSetShaderResources(WaterShoreSlot,1,&empty);
        ctx->PSSetConstantBuffers(WaterShoreConstants,1,&empty_buffer);
        ctx->PSSetShaderResources(ShoreMapView::LightingTextureSlot,1,&empty);
        ctx->PSSetConstantBuffers(ShoreMapView::LightingConstantsSlot,1,&empty_buffer);
    }
    impl_->InvalidateBindings();
    Release(impl_->shore_transform);
    Release(impl_->shore_map);
}
HRESULT NativeWorldGeometryDX11::SetLevelShoreMap(const std::uint8_t* distances,unsigned width,unsigned height,const float (&world_to_uv)[4])
{
    ReleaseLevelShoreMap();
    if(!distances || !width || !height) return E_INVALIDARG;
    HRESULT hr=impl_->Check();
    if(FAILED(hr)) return hr;
    auto* dev=impl_->device.BorrowedView().device;
    D3D11_TEXTURE2D_DESC td={};
    td.Width=width; td.Height=height; td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_R8_UNORM; td.Usage=D3D11_USAGE_IMMUTABLE; td.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data={distances,width,0};
    ID3D11Texture2D* tex=nullptr;
    hr=dev->CreateTexture2D(&td,&data,&tex);
    if(SUCCEEDED(hr)) hr=dev->CreateShaderResourceView(tex,nullptr,&impl_->shore_map);
    Release(tex);
    if(SUCCEEDED(hr)){
        D3D11_BUFFER_DESC desc={};
        desc.ByteWidth=sizeof(world_to_uv); desc.Usage=D3D11_USAGE_IMMUTABLE; desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        D3D11_SUBRESOURCE_DATA cb={world_to_uv,0,0};
        hr=dev->CreateBuffer(&desc,&cb,&impl_->shore_transform);
    }
    if(FAILED(hr)) ReleaseLevelShoreMap();
    return hr;
}
const char* NativeWorldGeometryDX11::LastDiagnostic() const { return impl_->error.c_str(); }
void NativeWorldGeometryDX11::InvalidateBindings() { impl_->InvalidateBindings(); }
NativeWorldGeometryDX11::SubmissionStats NativeWorldGeometryDX11::ReadSubmissionStats() const { return impl_->stats; }
void NativeWorldGeometryDX11::ResetSubmissionStats() { impl_->stats=SubmissionStats(); }

HRESULT NativeWorldGeometryDX11::CreateVertexBuffer(const void* bytes,std::size_t count,const NativeWorldVertexLayoutDX11& layout,NativeWorldVertexBufferDX11*& out,bool dynamic)
{
    out=nullptr; HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if ((!bytes&&!dynamic)||!count||count>UINT_MAX||!ValidLayout(layout)||count<layout.stride||(!dynamic&&count%layout.stride))
        return impl_->Fail(E_INVALIDARG,"Invalid source vertex buffer size/declaration");
    auto* v=new NativeWorldVertexBufferDX11;
    v->storage=std::make_shared<NativeWorldVertexStorageDX11>();
    v->owner=impl_; v->elements.assign(layout.elements,layout.elements+layout.element_count);
    v->stride=layout.stride; v->count=static_cast<unsigned>(count/layout.stride); v->bytes=static_cast<unsigned>(count); v->dynamic=dynamic; v->key=LayoutKey(layout);
    D3D11_BUFFER_DESC d={}; d.ByteWidth=v->bytes; d.Usage=dynamic?D3D11_USAGE_DYNAMIC:D3D11_USAGE_IMMUTABLE;
    d.CPUAccessFlags=dynamic?D3D11_CPU_ACCESS_WRITE:0; d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA data={}; data.pSysMem=bytes;
    hr=impl_->device.BorrowedView().device->CreateBuffer(&d,bytes?&data:nullptr,&v->buffer);
    v->storage->buffer=v->buffer;
    if (FAILED(hr)) { delete v; return impl_->Fail(hr,"Create native world vertex buffer failed"); }
    impl_->vertices.insert(v); out=v; return S_OK;
}
HRESULT NativeWorldGeometryDX11::CreateDynamicVertexBuffer(std::size_t count,const NativeWorldVertexLayoutDX11& layout,NativeWorldVertexBufferDX11*& out)
{
    return CreateVertexBuffer(nullptr,count,layout,out,true);
}
HRESULT NativeWorldGeometryDX11::CreateVertexBufferView(NativeWorldVertexBufferDX11& source,const NativeWorldVertexLayoutDX11& layout,NativeWorldVertexBufferDX11*& out)
{
    out=nullptr;HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    if(source.owner!=impl_||!source.dynamic||!source.storage||source.storage->mapped_context||!ValidLayout(layout)||source.bytes<layout.stride)
        return impl_->Fail(E_INVALIDARG,"Invalid shared dynamic vertex view ownership/layout/map state");
    auto* view=new NativeWorldVertexBufferDX11;
    view->owner=impl_;view->storage=source.storage;view->buffer=source.buffer;
    view->bytes=source.bytes;view->stride=layout.stride;view->count=source.bytes/layout.stride;view->dynamic=true;
    view->elements.assign(layout.elements,layout.elements+layout.element_count);view->key=LayoutKey(layout);
    impl_->vertices.insert(view);out=view;return S_OK;
}
HRESULT NativeWorldGeometryDX11::MapVertexBuffer(NativeWorldVertexBufferDX11& v,std::size_t offset,std::size_t count,NativeWorldMapDX11 mode,void*& data)
{
    data=nullptr; HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (v.owner!=impl_||!v.dynamic||v.storage->mapped_context||!count||offset>v.bytes||count>v.bytes-offset||
        (mode!=NativeWorldMapDX11::Discard&&mode!=NativeWorldMapDX11::NoOverwrite))
        return impl_->Fail(E_INVALIDARG,"Invalid dynamic vertex map ownership/range/mode/lock state");
    auto* ctx=impl_->device.BorrowedView().context; D3D11_MAPPED_SUBRESOURCE map={};
    hr=ctx->Map(v.buffer,0,mode==NativeWorldMapDX11::Discard?D3D11_MAP_WRITE_DISCARD:D3D11_MAP_WRITE_NO_OVERWRITE,0,&map);
    if (FAILED(hr)) return impl_->Fail(hr,"Map native dynamic vertex buffer failed");
    ctx->AddRef(); v.storage->mapped_context=ctx;v.storage->mapped_view=&v;data=static_cast<unsigned char*>(map.pData)+offset;
    if (mode==NativeWorldMapDX11::Discard) ++impl_->stats.vertex_discard_maps; else ++impl_->stats.vertex_no_overwrite_maps;
    return S_OK;
}
HRESULT NativeWorldGeometryDX11::UnmapVertexBuffer(NativeWorldVertexBufferDX11& v)
{
    if (v.owner!=impl_||!v.storage->mapped_context||v.storage->mapped_view!=&v) return impl_->Fail(E_INVALIDARG,"Unmap requires the owned mapping view");
    v.storage->Unmap();return S_OK;
}
HRESULT NativeWorldGeometryDX11::UpdateVertexBuffer(NativeWorldVertexBufferDX11& v,const void* bytes,std::size_t count)
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (v.owner!=impl_||!v.dynamic||!bytes||count!=v.bytes) return impl_->Fail(E_INVALIDARG,"Dynamic vertex update requires the original full byte range");
    void* data=nullptr; hr=MapVertexBuffer(v,0,count,NativeWorldMapDX11::Discard,data); if (FAILED(hr)) return hr;
    std::memcpy(data,bytes,count); return UnmapVertexBuffer(v);
}
HRESULT NativeWorldGeometryDX11::CreateIndexBuffer(const std::uint16_t* indices,std::uint32_t count,NativeWorldIndexBufferDX11*& out)
{
    out=nullptr; HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (!indices||!count||count>UINT_MAX/2) return impl_->Fail(E_INVALIDARG,"Invalid source index buffer size");
    auto* v=new NativeWorldIndexBufferDX11; v->owner=impl_; v->count=count;
    D3D11_BUFFER_DESC d={}; d.ByteWidth=count*2; d.Usage=D3D11_USAGE_IMMUTABLE; d.BindFlags=D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA data={}; data.pSysMem=indices;
    hr=impl_->device.BorrowedView().device->CreateBuffer(&d,&data,&v->buffer);
    if (FAILED(hr)) { delete v; return impl_->Fail(hr,"Create native world index buffer failed"); }
    impl_->indices.insert(v); out=v; return S_OK;
}
void NativeWorldGeometryDX11::DestroyVertexBuffer(NativeWorldVertexBufferDX11*& p) { if (p&&impl_->vertices.erase(p)) { impl_->InvalidateBindings(); delete p; p=nullptr; } }
void NativeWorldGeometryDX11::DestroyIndexBuffer(NativeWorldIndexBufferDX11*& p) { if (p&&impl_->indices.erase(p)) { impl_->InvalidateBindings(); delete p; p=nullptr; } }
void NativeWorldGeometryDX11::DestroyProgram(NativeWorldProgramDX11*& p) { if (p&&impl_->programs.erase(p)) { impl_->InvalidateBindings(); delete p; p=nullptr; } }
std::uint32_t NativeWorldGeometryDX11::ActiveTextureMask(const NativeWorldProgramDX11& p) const { return p.owner==impl_?p.texture_mask:0; }
std::uint32_t NativeWorldGeometryDX11::SourceSamplerStage(const NativeWorldProgramDX11& p,std::uint32_t slot) const
{
    return p.owner==impl_&&p.source_samplers&&slot<16&&p.source_samplers->source_stage[slot]!=255?
        p.source_samplers->source_stage[slot]:UINT32_MAX;
}
bool NativeWorldGeometryDX11::UsesDetailParameters(const NativeWorldProgramDX11& p) const { return p.owner==impl_&&p.detail_parameters; }

HRESULT NativeWorldGeometryDX11::CreateProgram(const NativeWorldProgramDescDX11& d,NativeWorldVertexBufferDX11& vertices,NativeWorldProgramDX11*& out)
{
    out=nullptr; HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    const bool screen=d.screen!=NativeWorldScreenEquationDX11::None;
    if(d.pixel_shader&&std::strcmp(d.pixel_shader,"particle2t")==0&&(!d.vertex_shader||std::strcmp(d.vertex_shader,"model_distort2t")!=0))
        return impl_->Fail(E_INVALIDARG,"particle2t requires its source two-UV vertex program");
    if (!d.vertex_shader||!d.pixel_shader||(!screen&&(!FindSource(std::string(d.vertex_shader)+".vs")||!FindSource(std::string(d.pixel_shader)+".ps")))||
        (screen&&(d.lighting||unsigned(d.screen)>unsigned(NativeWorldScreenEquationDX11::Wallmark)))||
        vertices.owner!=impl_||!ValidState(d.state)||int(d.skin)<-1||int(d.skin)>2) return impl_->Fail(E_INVALIDARG,"Unsupported SoC geometry program/state/layout");
    auto* p=new NativeWorldProgramDX11; p->owner=impl_; p->layout_key=vertices.key; p->skin=d.skin;
    p->particle_alpha=!screen&&native_world_shader::IsParticlePixel(d.pixel_shader);
    p->terrain=!screen&&std::strncmp(d.pixel_shader,"deffer_impl_",12)==0;
    p->shadow=std::string(d.vertex_shader).find("shadow_direct_")==0;
    p->opaque_sun_caster=std::strcmp(d.vertex_shader,"shadow_direct_base")==0 && std::strcmp(d.pixel_shader,"dumb")==0;
    p->model=!screen&&(std::string(d.vertex_shader).find("deffer_model_")==0||std::string(d.vertex_shader).find("shadow_direct_model")==0||std::string(d.vertex_shader).find("model_")==0); std::copy(d.samplers,d.samplers+16,p->samplers);
    p->source_samplers=NativeWorldFindSamplerMetadataDX11(d.pixel_shader,d.static_sun);
    // Shadow source tables are independent of static sun/skin/HW depth mode.
    static const NativeWorldSamplerMetadataDX11 shadow_solid={"shadow_direct_base",false,{255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255}};
    static const NativeWorldSamplerMetadataDX11 shadow_dumb={"dumb",false,{255,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255}};
    static const NativeWorldSamplerMetadataDX11 shadow_aref={"shadow_direct_base_aref",false,{0,255,255,255,255,255,255,255,255,255,255,255,255,255,255,255}};
    if(std::strcmp(d.pixel_shader,shadow_solid.pixel_shader)==0)p->source_samplers=&shadow_solid;
    if(std::strcmp(d.pixel_shader,shadow_dumb.pixel_shader)==0)p->source_samplers=&shadow_dumb;
    if(std::strcmp(d.pixel_shader,shadow_aref.pixel_shader)==0)p->source_samplers=&shadow_aref;
    if(screen)p->source_samplers=&shadow_aref; // Fixed-function stage zero.
    if (!p->source_samplers) { delete p; return impl_->Fail(E_INVALIDARG,"Missing literal SoC sampler metadata for native world program"); }
    const auto* vertex_constants=NativeWorldFindConstantMetadataDX11(d.vertex_shader,true);
    const auto* pixel_constants=NativeWorldFindConstantMetadataDX11(d.pixel_shader,false);
    if ((!vertex_constants||!pixel_constants)&&!p->shadow&&!screen) { delete p; return impl_->Fail(E_INVALIDARG,"Missing literal SoC constant metadata for native world program"); }
    p->detail_parameters=!p->shadow&&!screen&&(vertex_constants->detail||pixel_constants->detail);
    auto* dev=impl_->device.BorrowedView().device;
    const auto vertex_text=native_world_shader::Vertex(d,vertices.Layout());
    const auto pixel_text=native_world_shader::Pixel(d);
    p->vertex_program=impl_->vertex_programs[vertex_text].lock();
    if (!p->vertex_program) {
        auto vertex=std::make_shared<NativeWorldVertexProgramDX11>();
        hr=impl_->Compile(vertex_text,"vs_5_0",&vertex->code);
        if (SUCCEEDED(hr)) { hr=dev->CreateVertexShader(vertex->code->GetBufferPointer(),vertex->code->GetBufferSize(),nullptr,&vertex->shader); if (SUCCEEDED(hr)) ++impl_->stats.vertex_shader_creates; }
        if (SUCCEEDED(hr)) { p->vertex_program=vertex; impl_->vertex_programs[vertex_text]=vertex; }
    }
    // Byte offsets/stride do not occur in HLSL. They remain part of the input
    // layout identity, independently of the shared vertex shader identity.
    const auto input_key=vertex_text+'\x1f'+vertices.key;
    p->input_layout=impl_->input_layouts[input_key].lock();
    if (SUCCEEDED(hr)&&!p->input_layout) {
        auto input=std::make_shared<NativeWorldLayoutDX11>();
        std::vector<D3D11_INPUT_ELEMENT_DESC> elements;
        for (const auto& e:vertices.elements) elements.push_back({native_world_shader::Semantic(e.semantic),e.semantic_index,Format(e.type),0,e.offset,D3D11_INPUT_PER_VERTEX_DATA,0});
        auto* code=p->vertex_program->code;
        hr=dev->CreateInputLayout(elements.data(),static_cast<UINT>(elements.size()),code->GetBufferPointer(),code->GetBufferSize(),&input->layout);
        if (SUCCEEDED(hr)) { ++impl_->stats.layout_creates; p->input_layout=input; impl_->input_layouts[input_key]=input; }
    }
    p->pixel_program=impl_->pixel_programs[pixel_text].lock();
    if (SUCCEEDED(hr)&&!p->pixel_program) {
        auto pixel=std::make_shared<NativeWorldPixelProgramDX11>(); ID3DBlob* code=nullptr;
        hr=impl_->Compile(pixel_text,"ps_5_0",&code);
        if (SUCCEEDED(hr)) { hr=dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&pixel->shader); if (SUCCEEDED(hr)) ++impl_->stats.pixel_shader_creates; }
        ID3D11ShaderReflection* reflection=nullptr;
        if (SUCCEEDED(hr)) hr=D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),__uuidof(ID3D11ShaderReflection),reinterpret_cast<void**>(&reflection));
        if (SUCCEEDED(hr)) {
            D3D11_SHADER_DESC desc={}; hr=reflection->GetDesc(&desc);
            for (UINT resource=0;SUCCEEDED(hr)&&resource<desc.BoundResources;++resource) {
                D3D11_SHADER_INPUT_BIND_DESC binding={}; hr=reflection->GetResourceBindingDesc(resource,&binding);
                if (FAILED(hr)) break;
                if(binding.Type==D3D_SIT_CBUFFER && binding.BindPoint==WaterSurfaceLightConstants &&
                   std::strcmp(binding.Name,"WaterSurfaceLight")==0)pixel->uses_surface_light=true;
                if (binding.Type==D3D_SIT_TEXTURE||binding.Type==D3D_SIT_SAMPLER) {
                    // The water pass owns t16 separately from the 16 literal material samplers.
                    if (binding.Type==D3D_SIT_TEXTURE && binding.BindPoint==16 && binding.BindCount==1 &&
                        !screen && std::strcmp(d.pixel_shader,"water")==0 && std::strcmp(binding.Name,"water_planar_scene")==0) continue;
                    if (binding.BindPoint>=16||binding.BindCount>16-binding.BindPoint) { hr=E_INVALIDARG; break; }
                    unsigned& mask=binding.Type==D3D_SIT_TEXTURE?pixel->texture_mask:pixel->sampler_mask;
                    for (UINT n=0;n<binding.BindCount;++n) mask|=1u<<(binding.BindPoint+n);
                }
            }
        }
        Release(reflection); Release(code);
        if (SUCCEEDED(hr)) { p->pixel_program=pixel; impl_->pixel_programs[pixel_text]=pixel; }
    }
    if (SUCCEEDED(hr)) {
        p->vs=p->vertex_program->shader; p->layout=p->input_layout->layout;
        p->ps=p->pixel_program->shader; p->texture_mask=p->pixel_program->texture_mask; p->sampler_mask=p->pixel_program->sampler_mask;
        unsigned source_mask=0;
        for (unsigned slot=0;slot<16;++slot) if (p->source_samplers->source_stage[slot]!=255) source_mask|=1u<<slot;
        // Only the two native water programs can reflect these engine inputs.
        // Keep them out of ActiveTextureMask and the material texture resolver.
        const bool water=!screen&&(std::strcmp(d.pixel_shader,"water")==0||std::strcmp(d.pixel_shader,"waterd")==0);
        p->water_color=water && std::strcmp(d.pixel_shader,"water")==0;
        if (water) {
            const unsigned direct=1u<<WaterDirectSlot, shore=1u<<WaterShoreSlot;
            const unsigned rain=1u<<WaterRainView::ForwardSlot;
            const unsigned reflections=(1u<<WaterReflectionSlot)|(1u<<WaterExposureSlot);
            const unsigned allowed=WaterSceneMask | rain | (p->water_color ? direct|shore|reflections : 0u);
            const unsigned auxiliary=p->texture_mask & ~source_mask;
            if (!(source_mask & allowed) && !(auxiliary & ~allowed) && (p->texture_mask & source_mask)==source_mask) {
                p->soft_water=!d.state.depth_write;
                p->uses_direct_map=(auxiliary & direct)!=0;
                p->uses_rain_map=(auxiliary & rain)!=0;
                p->uses_shore_map=(auxiliary & shore)!=0;
                p->texture_mask=source_mask;
                if(p->uses_shore_map) p->samplers[WaterShoreSlot]={3,3,3,2,1,2};
            }
        }
        if (p->texture_mask!=source_mask) hr=impl_->Fail(E_UNEXPECTED,"Native world texture mask differs from literal SoC sampler metadata");
    }
    D3D11_DEPTH_STENCIL_DESC ds={}; ds.DepthEnable=d.state.depth_test; ds.DepthWriteMask=d.state.depth_write?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;
    ds.DepthFunc=static_cast<D3D11_COMPARISON_FUNC>(d.state.depth_function); ds.StencilEnable=!p->shadow; ds.StencilReadMask=ds.StencilWriteMask=255;
    ds.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_REPLACE,D3D11_COMPARISON_ALWAYS}; ds.BackFace=ds.FrontFace;
    if (SUCCEEDED(hr)) hr=dev->CreateDepthStencilState(&ds,&p->depth);
    D3D11_BLEND_DESC bs={}; auto& b=bs.RenderTarget[0]; b.BlendEnable=d.state.blend;
    b.SrcBlend=static_cast<D3D11_BLEND>(d.state.source_blend); b.DestBlend=static_cast<D3D11_BLEND>(d.state.destination_blend);
    b.BlendOp=static_cast<D3D11_BLEND_OP>(d.state.blend_operation); b.SrcBlendAlpha=b.SrcBlend; b.DestBlendAlpha=b.DestBlend; b.BlendOpAlpha=b.BlendOp;
    // D3D9 non-separate alpha uses alpha equivalents of color blend factors.
    if (b.SrcBlendAlpha==D3D11_BLEND_SRC_COLOR) b.SrcBlendAlpha=D3D11_BLEND_SRC_ALPHA;
    if (b.SrcBlendAlpha==D3D11_BLEND_INV_SRC_COLOR) b.SrcBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    if (b.SrcBlendAlpha==D3D11_BLEND_DEST_COLOR) b.SrcBlendAlpha=D3D11_BLEND_DEST_ALPHA;
    if (b.SrcBlendAlpha==D3D11_BLEND_INV_DEST_COLOR) b.SrcBlendAlpha=D3D11_BLEND_INV_DEST_ALPHA;
    if (b.DestBlendAlpha==D3D11_BLEND_SRC_COLOR) b.DestBlendAlpha=D3D11_BLEND_SRC_ALPHA;
    if (b.DestBlendAlpha==D3D11_BLEND_INV_SRC_COLOR) b.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    if (b.DestBlendAlpha==D3D11_BLEND_DEST_COLOR) b.DestBlendAlpha=D3D11_BLEND_DEST_ALPHA;
    if (b.DestBlendAlpha==D3D11_BLEND_INV_DEST_COLOR) b.DestBlendAlpha=D3D11_BLEND_INV_DEST_ALPHA;
    if (b.SrcBlendAlpha==D3D11_BLEND_SRC_ALPHA_SAT) b.SrcBlendAlpha=D3D11_BLEND_ONE;
    if (b.DestBlendAlpha==D3D11_BLEND_SRC_ALPHA_SAT) b.DestBlendAlpha=D3D11_BLEND_ONE;
    b.RenderTargetWriteMask=static_cast<UINT8>(d.state.color_write_mask);
    // Preserve the source blend on the three original targets. Object history
    // belongs to the visible receiver, so its auxiliary channel is never blended.
    bs.IndependentBlendEnable=TRUE;
    bs.RenderTarget[1]=bs.RenderTarget[2]=b;
    bs.RenderTarget[3].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED;
    bs.RenderTarget[4].RenderTargetWriteMask=(b.RenderTargetWriteMask & (D3D11_COLOR_WRITE_ENABLE_RED |
        D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE)) ? D3D11_COLOR_WRITE_ENABLE_RED : 0;
    if (SUCCEEDED(hr)) hr=dev->CreateBlendState(&bs,&p->blend);
    D3D11_RASTERIZER_DESC rs={}; rs.FillMode=D3D11_FILL_SOLID; rs.DepthClipEnable=TRUE;
    rs.CullMode=d.state.cull==1?D3D11_CULL_NONE:(d.state.cull==2?D3D11_CULL_FRONT:D3D11_CULL_BACK);
    rs.FrontCounterClockwise=FALSE;
    if (SUCCEEDED(hr)) hr=dev->CreateRasterizerState(&rs,&p->raster);
    if (FAILED(hr)) { delete p; if (impl_->error.empty()) impl_->error="Create native world program/pipeline failed"; return hr; }
    impl_->programs.insert(p); out=p; return S_OK;
}

HRESULT NativeWorldGeometryDX11::Resize(std::uint32_t width,std::uint32_t height,NativeWorldAlbedoDX11 profile)
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (!width||!height||static_cast<unsigned>(profile)>2) return impl_->Fail(E_INVALIDARG,"Invalid native G-buffer dimensions/profile");
    if (width==impl_->width&&height==impl_->height&&profile==impl_->profile) return S_OK;
    impl_->ClearTargets(); impl_->width=width; impl_->height=height; impl_->profile=profile;
    hr=impl_->TargetCreate(impl_->position,DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (SUCCEEDED(hr)) hr=impl_->TargetCreate(impl_->normal,DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (SUCCEEDED(hr)) hr=impl_->TargetCreate(impl_->albedo,profile==NativeWorldAlbedoDX11::FullRGBA16?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM);
    if (SUCCEEDED(hr)&&profile==NativeWorldAlbedoDX11::TransferRGBA8) hr=impl_->TargetCreate(impl_->temporary,DXGI_FORMAT_R16G16B16A16_FLOAT);
    auto* dev=impl_->device.BorrowedView().device;
    D3D11_TEXTURE2D_DESC td={}; td.Width=width; td.Height=height; td.MipLevels=td.ArraySize=1; td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_R24G8_TYPELESS; td.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
    if (SUCCEEDED(hr)) hr=dev->CreateTexture2D(&td,nullptr,&impl_->depth_texture);
    D3D11_DEPTH_STENCIL_VIEW_DESC dd={}; dd.Format=DXGI_FORMAT_D24_UNORM_S8_UINT; dd.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
    if (SUCCEEDED(hr)) hr=dev->CreateDepthStencilView(impl_->depth_texture,&dd,&impl_->depth_target);
    dd.Flags=D3D11_DSV_READ_ONLY_DEPTH;
    if (SUCCEEDED(hr)) hr=dev->CreateDepthStencilView(impl_->depth_texture,&dd,&impl_->depth_read_only);
    D3D11_SHADER_RESOURCE_VIEW_DESC sd={}; sd.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS; sd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D; sd.Texture2D.MipLevels=1;
    if (SUCCEEDED(hr)) hr=dev->CreateShaderResourceView(impl_->depth_texture,&sd,&impl_->depth_srv);
    if (SUCCEEDED(hr)) hr=impl_->ConstantBuffers();
    if (FAILED(hr)) { impl_->ClearTargets(); return impl_->Fail(hr,"Create native G-buffer targets failed"); }
    return S_OK;
}
void NativeWorldGeometryDX11::ReleaseTargets() { impl_->ClearTargets(); }
NativeWorldGeometryDX11::Targets NativeWorldGeometryDX11::BorrowedTargets() const
{
    return {impl_->position.srv,impl_->normal.srv,impl_->albedo.srv,impl_->depth_srv,
        impl_->position.rtv,impl_->normal.rtv,impl_->albedo.rtv,impl_->depth_target,impl_->width,impl_->height,impl_->profile,impl_->depth_read_only,impl_->stencil_srv,impl_->rain_classification?impl_->object_wetness.srv:nullptr};
}
ID3D11Buffer* NativeWorldGeometryDX11::BorrowedIndexBuffer(const NativeWorldIndexBufferDX11& view) const
{
    return view.owner==impl_ ? view.buffer : nullptr;
}
ID3D11Buffer* NativeWorldGeometryDX11::BorrowedVertexBuffer(const NativeWorldVertexBufferDX11& view) const
{
    return view.owner==impl_&&view.storage&&!view.storage->mapped_context?view.buffer:nullptr;
}
ID3D11RenderTargetView* NativeWorldGeometryDX11::BorrowedSceneColorTarget(std::uint32_t index) const
{
    if(index==0)return impl_->position.rtv;
    if(index==1)return impl_->normal.rtv;
    if(index==2)return impl_->profile==NativeWorldAlbedoDX11::TransferRGBA8?impl_->temporary.rtv:impl_->albedo.rtv;
    if(index==3)return impl_->rain_classification?impl_->object_wetness.rtv:nullptr;
    return nullptr;
}
HRESULT NativeWorldGeometryDX11::PrepareScene(bool rain_classification)
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (!impl_->depth_target) return impl_->Fail(E_UNEXPECTED,"PrepareScene requires allocated targets");
    if(rain_classification&&!impl_->stencil_srv){
        D3D11_SHADER_RESOURCE_VIEW_DESC sd={};sd.Format=DXGI_FORMAT_X24_TYPELESS_G8_UINT;sd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sd.Texture2D.MipLevels=1;
        hr=impl_->device.BorrowedView().device->CreateShaderResourceView(impl_->depth_texture,&sd,&impl_->stencil_srv);
        if(FAILED(hr))return impl_->Fail(hr,"Create rain classification stencil view failed");
    }
    if(rain_classification&&!impl_->object_wetness.rtv){
        hr=impl_->TargetCreate(impl_->object_wetness,DXGI_FORMAT_R16_FLOAT);
        if(FAILED(hr))return impl_->Fail(hr,"Create retained object wetness target failed");
    }
    if(rain_classification){const float zero[4]={};impl_->device.BorrowedView().context->ClearRenderTargetView(impl_->object_wetness.rtv,zero);}
    impl_->rain_classification=rain_classification;
    impl_->InvalidateBindings();
    impl_->device.BorrowedView().context->ClearDepthStencilView(impl_->depth_target,D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    return S_OK;
}
bool NativeWorldGeometryDX11::RainClassificationEnabled()const{return impl_->rain_classification;}
HRESULT NativeWorldGeometryDX11::ClearRainClassification()
{
    if(!impl_->rain_classification)return S_OK;
    HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    if(impl_->scene||!impl_->depth_target)return impl_->Fail(E_UNEXPECTED,"Rain classification cleanup requires a completed geometry phase");
    hr=impl_->ClassificationProgram();if(FAILED(hr))return impl_->Fail(hr,"Create rain classification cleanup state failed");
    auto* ctx=impl_->device.BorrowedView().context;ID3D11ShaderResourceView* empty[16]={};
    ctx->PSSetShaderResources(0,16,empty);ctx->OMSetRenderTargets(0,nullptr,impl_->depth_target);
    const D3D11_VIEWPORT viewport={0,0,float(impl_->width),float(impl_->height),0,1};ctx->RSSetViewports(1,&viewport);
    ctx->IASetInputLayout(nullptr);ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(impl_->classification_vs,nullptr,0);ctx->PSSetShader(nullptr,nullptr,0);
    ctx->GSSetShader(nullptr,nullptr,0);ctx->HSSetShader(nullptr,nullptr,0);ctx->DSSetShader(nullptr,nullptr,0);
    ctx->OMSetDepthStencilState(impl_->classification_depth,1);ctx->OMSetBlendState(nullptr,nullptr,~0u);ctx->RSSetState(impl_->classification_raster);
    ctx->Draw(3,0);++impl_->stats.rain_classification_clears;
    ctx->OMSetRenderTargets(0,nullptr,nullptr);impl_->rain_classification=false;
    impl_->InvalidateBindings();NativeWorldInvalidateCoreDX11(impl_->core);return S_OK;
}
HRESULT NativeWorldGeometryDX11::BeginScene(std::uint32_t anisotropy,float mip_bias)
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (!impl_->depth_target||anisotropy<1||anisotropy>16) return impl_->Fail(E_INVALIDARG,"BeginScene requires targets and valid source anisotropy");
    impl_->shadow=impl_->surface=false;impl_->target_pass=ShadowPass();impl_->cull_override=false;
    impl_->InvalidateBindings(); impl_->minimum_depth=0; impl_->maximum_depth=1; impl_->BindTargets();
    impl_->anisotropy=anisotropy; impl_->mip_bias=mip_bias; impl_->scene=true;
    NativeWorldSetAnisotropyDX11(impl_->core,anisotropy);
    NativeWorldInvalidateCoreDX11(impl_->core); return S_OK;
}
HRESULT NativeWorldGeometryDX11::BeginShadowPass(const ShadowPass& pass,std::uint32_t anisotropy,float mip_bias)
{
    HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    if(!pass.depth||!pass.width||!pass.height||pass.x>pass.target_width||pass.y>pass.target_height||
        pass.width>pass.target_width-pass.x||pass.height>pass.target_height-pass.y||pass.cull<1||pass.cull>3||pass.color_write_mask>15||anisotropy<1||anisotropy>16)
        return impl_->Fail(E_INVALIDARG,"Invalid explicit shadow target/viewport/state");
    hr=impl_->ConstantBuffers();if(FAILED(hr))return hr;
    impl_->shadow=true;impl_->surface=false;impl_->target_pass=pass;impl_->scene=true;impl_->minimum_depth=0;impl_->maximum_depth=1;
    impl_->surface_alpha_precision=SourceAlphaTestMode(pass.colors[0]);
    impl_->anisotropy=anisotropy;impl_->mip_bias=mip_bias;impl_->InvalidateBindings();impl_->BindTargets();
    NativeWorldSetAnisotropyDX11(impl_->core,anisotropy);NativeWorldInvalidateCoreDX11(impl_->core);
    // phase_smap sets cull immediately, including special-only graphs whose
    // translucent projector fill precedes the first geometry draw.
    return RestoreSourceCull(pass.cull);
}
HRESULT NativeWorldGeometryDX11::EndShadowPass()
{
    if(!impl_->scene||!impl_->shadow)return impl_->Fail(E_UNEXPECTED,"EndShadowPass without BeginShadowPass");
    HRESULT hr=S_OK;
    if (!impl_->sun_contact_draws.empty()) {
        auto* ctx=impl_->device.BorrowedView().context;
        D3D11_RECT saved[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
        UINT count=ARRAYSIZE(saved);
        ctx->RSGetScissorRects(&count,saved);
        hr=impl_->DrawSunContact();
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->RSSetScissorRects(count,saved);
    }
    impl_->ClearSunContact();
    impl_->scene=impl_->shadow=impl_->surface=false;
    impl_->target_pass=ShadowPass();
    impl_->InvalidateBindings();
    NativeWorldInvalidateCoreDX11(impl_->core);
    return hr;
}
HRESULT NativeWorldGeometryDX11::SetShadowColorWriteMask(std::uint32_t mask)
{
    if(!impl_->scene||!impl_->shadow||mask>15)return impl_->Fail(E_INVALIDARG,"Shadow color transition requires an active source shadow phase");
    impl_->target_pass.color_write_mask=mask;impl_->InvalidateBindings();return S_OK;
}
void NativeWorldGeometryDX11::SetWaterSurfaceLightSource(NativeWaterSurfaceLightSourceDX11 source)
{
    impl_->water_light_source=source;
    impl_->water_light_valid=false;
}
void NativeWorldGeometryDX11::InvalidateWaterSurfaceLight()
{
    impl_->water_light_valid=false;
    impl_->bound.water_surface_light=nullptr;
}
HRESULT NativeWorldGeometryDX11::BeginSurfacePass(const SurfacePass& pass,std::uint32_t anisotropy,float mip_bias)
{
    HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    const auto& stencil=pass.stencil;
    if(!pass.colors[0]||!pass.width||!pass.height||pass.x>pass.target_width||pass.y>pass.target_height||
        pass.width>pass.target_width-pass.x||pass.height>pass.target_height-pass.y||pass.cull<1||pass.cull>3||
        pass.color_write_mask>15||anisotropy<1||anisotropy>16||unsigned(pass.phase)>unsigned(NativeWorldSurfacePhaseDX11::Wallmarks)||
        (stencil.enabled&&!pass.depth)||stencil.function<1||stencil.function>8||stencil.read_mask>255||stencil.write_mask>255||
        stencil.fail<1||stencil.fail>8||stencil.depth_fail<1||stencil.depth_fail>8||stencil.pass<1||stencil.pass>8)
        return impl_->Fail(E_INVALIDARG,"Invalid explicit surface target/viewport/stencil state");
    hr=impl_->ConstantBuffers();if(FAILED(hr))return hr;
    impl_->shadow=false;impl_->surface=impl_->scene=true;impl_->target_pass=ShadowPass();
    std::copy(pass.colors,pass.colors+3,impl_->target_pass.colors);impl_->target_pass.depth=pass.depth;
    impl_->target_pass.target_width=pass.target_width;impl_->target_pass.target_height=pass.target_height;
    impl_->target_pass.x=pass.x;impl_->target_pass.y=pass.y;impl_->target_pass.width=pass.width;impl_->target_pass.height=pass.height;
    impl_->target_pass.cull=pass.cull;impl_->target_pass.color_write_mask=pass.color_write_mask;impl_->surface_stencil=stencil;
    impl_->water_scene_available=impl_->depth_target&&pass.depth==impl_->depth_target&&
        (pass.phase==NativeWorldSurfacePhaseDX11::Forward||pass.phase==NativeWorldSurfacePhaseDX11::Distortion)&&
        std::find(pass.colors,pass.colors+3,impl_->position.rtv)==pass.colors+3;
    impl_->surface_alpha_precision=SourceAlphaTestMode(pass.colors[0]);
    impl_->water_light_pass=pass.phase==NativeWorldSurfacePhaseDX11::Forward ||
                            pass.phase==NativeWorldSurfacePhaseDX11::Distortion;
    impl_->minimum_depth=0;impl_->maximum_depth=1;impl_->anisotropy=anisotropy;impl_->mip_bias=mip_bias;
    impl_->InvalidateBindings();impl_->BindTargets();
    NativeWorldSetAnisotropyDX11(impl_->core,anisotropy);NativeWorldInvalidateCoreDX11(impl_->core);return S_OK;
}
HRESULT NativeWorldGeometryDX11::EndSurfacePass()
{
    if(!impl_->scene||!impl_->surface)return impl_->Fail(E_UNEXPECTED,"EndSurfacePass without BeginSurfacePass");
    impl_->BindWaterDepth(false);
    if(impl_->water_light_bound) {
        ID3D11Buffer* empty=nullptr;
        impl_->device.BorrowedView().context->PSSetConstantBuffers(WaterSurfaceLightConstants,1,&empty);
        ++impl_->stats.constant_buffer_binds;
        impl_->water_light_bound=false;
    }
    impl_->water_light_pass=false;
    impl_->water_scene_available=false;
    impl_->scene=impl_->surface=false;impl_->target_pass=ShadowPass();impl_->InvalidateBindings();
    NativeWorldInvalidateCoreDX11(impl_->core);return S_OK;
}
void NativeWorldGeometryDX11::SetHudHbaoTarget(ID3D11RenderTargetView* target)
{
    impl_->hud_hbao_target = target;
    impl_->InvalidateBindings();
    impl_->BindTargets();
}
HRESULT NativeWorldGeometryDX11::SetDepthRange(float minimum,float maximum)
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if ((!impl_->width&&!impl_->shadow&&!impl_->surface)||!(minimum>=0&&maximum<=1&&minimum<=maximum)) return impl_->Fail(E_INVALIDARG,"Invalid source viewport depth range");
    const D3D11_VIEWPORT viewport={(impl_->shadow||impl_->surface)?float(impl_->target_pass.x):0,(impl_->shadow||impl_->surface)?float(impl_->target_pass.y):0,
        float((impl_->shadow||impl_->surface)?impl_->target_pass.width:impl_->width),float((impl_->shadow||impl_->surface)?impl_->target_pass.height:impl_->height),minimum,maximum};
    impl_->minimum_depth=minimum; impl_->maximum_depth=maximum;
    impl_->device.BorrowedView().context->RSSetViewports(1,&viewport); ++impl_->stats.viewport_binds; return S_OK;
}
HRESULT NativeWorldGeometryDX11::CurrentSourceCull(std::uint32_t& cull) const
{
    cull=0;HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    ID3D11RasterizerState* current=nullptr;impl_->device.BorrowedView().context->RSGetState(&current);
    D3D11_RASTERIZER_DESC desc={};desc.CullMode=D3D11_CULL_BACK;
    // A null D3D11 rasterizer is the default BACK/front-clockwise state.
    if(current){current->GetDesc(&desc);Release(current);}
    if(desc.CullMode==D3D11_CULL_NONE)cull=1;
    else if(desc.CullMode==D3D11_CULL_FRONT)cull=desc.FrontCounterClockwise?3:2;
    else if(desc.CullMode==D3D11_CULL_BACK)cull=desc.FrontCounterClockwise?2:3;
    else return impl_->Fail(E_UNEXPECTED,"Native rasterizer has no source cull equivalent");
    return S_OK;
}
HRESULT NativeWorldGeometryDX11::RestoreSourceCull(std::uint32_t cull)
{
    HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    if(cull<1||cull>3)return impl_->Fail(E_INVALIDARG,"Invalid source cull mode");
    // Particle helpers request and restore their own source cull mode.
    // Only an explicitly fixed shadow pass overrides those nested changes.
    if(impl_->shadow&&impl_->target_pass.fixed_cull)cull=impl_->target_pass.cull;
    const auto view=impl_->device.BorrowedView();ID3D11RasterizerState* current=nullptr;
    view.context->RSGetState(&current);D3D11_RASTERIZER_DESC desc={};
    if(current){current->GetDesc(&desc);Release(current);}
    else{desc.FillMode=D3D11_FILL_SOLID;desc.DepthClipEnable=TRUE;}
    desc.CullMode=cull==1?D3D11_CULL_NONE:((cull==2)!=bool(desc.FrontCounterClockwise)?D3D11_CULL_FRONT:D3D11_CULL_BACK);
    const std::string key(reinterpret_cast<const char*>(&desc),sizeof(desc));
    auto found=impl_->source_cull_cache.find(key);
    if(found==impl_->source_cull_cache.end()){
        ID3D11RasterizerState* state=nullptr;hr=view.device->CreateRasterizerState(&desc,&state);
        if(FAILED(hr))return hr;found=impl_->source_cull_cache.emplace(key,state).first;
    }
    view.context->RSSetState(found->second);++impl_->stats.pipeline_state_binds;
    // A source cull change inside a borrowed phase must survive the next draw's
    // phase override. Only raster state changed; private other bindings remain.
    if(impl_->shadow||impl_->surface)impl_->target_pass.cull=cull;
    else if(impl_->scene){impl_->cull_override=true;impl_->explicit_cull=cull;}
    impl_->bound.raster=found->second;
    NativeWorldInvalidateCoreDX11(impl_->core);return S_OK;
}
HRESULT NativeWorldGeometryDX11::PrepareSunContactEdges()
{
    return impl_->PrepareSunContactEdges(impl_->device.BorrowedView().device);
}

void NativeWorldGeometryDX11::SetSunContactTarget(ID3D11DepthStencilView* target,const SunContactRegion& region)
{
    impl_->sun_contact_depth=target;
    impl_->sun_contact_region=region;
}
HRESULT NativeWorldGeometryDX11::Draw(const NativeWorldDrawDX11& d)
{return DrawImpl(d,true,0,0);}
HRESULT NativeWorldGeometryDX11::DrawTriangleStrip(const NativeWorldDrawDX11& d)
{return DrawImpl(d,true,0,0,true);}
HRESULT NativeWorldGeometryDX11::DrawVertices(const NativeWorldDrawDX11& d,std::uint32_t count,std::uint32_t first)
{return DrawImpl(d,false,count,first);}
HRESULT NativeWorldGeometryDX11::DrawImpl(const NativeWorldDrawDX11& d,bool indexed,std::uint32_t count,std::uint32_t first,bool strip)
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    auto* v=d.vertices; auto* i=d.indices; auto* p=d.program;
    if (!impl_->scene||!v||!p||!d.constants||v->owner!=impl_||v->storage->mapped_context||p->owner!=impl_||p->layout_key!=v->key)
        return impl_->Fail(E_INVALIDARG,"Invalid native geometry draw ownership/layout");
    if(indexed){
        if(!i||i->owner!=impl_||d.first_index>i->count||d.index_count>i->count-d.first_index||(strip?(d.index_count&&d.index_count<3):d.index_count%3)||d.base_vertex<0||unsigned(d.base_vertex)>=v->count)
            return impl_->Fail(E_INVALIDARG,"Invalid native indexed draw range");
        if(!d.index_count)return S_OK;
    }else{
        if(first>v->count||count>v->count-first||count%3)return impl_->Fail(E_INVALIDARG,"Invalid native non-indexed draw range");
        if(!count)return S_OK;
    }
    if (p->model&&(p->skin==NativeWorldSkinDX11::OneBone||p->skin==NativeWorldSkinDX11::TwoBones)&&
        (!d.bone_rows||!d.bone_row_count||d.bone_row_count>234||d.bone_row_count%3)) return impl_->Fail(E_INVALIDARG,"Source skinned draw requires 1..78 bone matrices");
    auto* ctx=impl_->device.BorrowedView().context;
    NativeWorldConstantsDX11 constants=*d.constants;
    if (p->water_color)
        constants.raster[3]=impl_->reflection_scene && impl_->surface && impl_->water_scene_available ? 1.f : 0.f;
    constants.raster[0]=1.0f/((impl_->shadow||impl_->surface)?impl_->target_pass.width:impl_->width); constants.raster[1]=-1.0f/((impl_->shadow||impl_->surface)?impl_->target_pass.height:impl_->height);
    constants.raster[2]=(impl_->surface||(impl_->shadow&&p->particle_alpha))?impl_->surface_alpha_precision:0;
    D3D11_MAPPED_SUBRESOURCE map={};
    if (!impl_->constants_valid||std::memcmp(&constants,&impl_->uploaded_constants,sizeof(constants))) {
        hr=ctx->Map(impl_->constants,0,D3D11_MAP_WRITE_DISCARD,0,&map); if (FAILED(hr)) return hr;
        std::memcpy(map.pData,&constants,sizeof(constants)); ctx->Unmap(impl_->constants,0);
        impl_->uploaded_constants=constants; impl_->constants_valid=true; ++impl_->stats.constant_uploads;
    }
    if (p->model&&(p->skin==NativeWorldSkinDX11::OneBone||p->skin==NativeWorldSkinDX11::TwoBones)) {
        if (d.bone_row_count>impl_->bone_valid_rows||std::memcmp(d.bone_rows,impl_->uploaded_bones.data(),d.bone_row_count*16)) {
            hr=ctx->Map(impl_->bones,0,D3D11_MAP_WRITE_DISCARD,0,&map); if (FAILED(hr)) return hr;
            std::memcpy(map.pData,d.bone_rows,d.bone_row_count*16); ctx->Unmap(impl_->bones,0);
            std::memcpy(impl_->uploaded_bones.data(),d.bone_rows,d.bone_row_count*16);
            impl_->bone_valid_rows=d.bone_row_count; ++impl_->stats.bone_uploads;
        }
    }
    ID3D11ShaderResourceView* textures[16]={};
    unsigned sampler_bias=0; std::memcpy(&sampler_bias,&impl_->mip_bias,4);
    if (!p->samplers_ready||p->sampler_anisotropy!=impl_->anisotropy||p->sampler_bias!=sampler_bias) {
        p->samplers_ready=false;
        for (unsigned slot=0;slot<16;++slot) if (p->sampler_mask&(1u<<slot)) {
            if (slot==WaterDirectSlot && p->uses_direct_map) continue;
            if (slot==WaterRainView::SamplerSlot && p->uses_rain_map) continue;
            hr=impl_->Sampler(p->samplers[slot],p->resolved_samplers[slot]); if (FAILED(hr)) return hr;
        }
        p->sampler_anisotropy=impl_->anisotropy; p->sampler_bias=sampler_bias; p->samplers_ready=true;
    }
    for (unsigned slot=0;slot<16;++slot) {
        if (p->texture_mask&(1u<<slot)) textures[slot]=NativeWorldTextureViewDX11(impl_->core,d.textures.slots[slot],d.textures.continual_time);
    }
    auto& bound=impl_->bound; auto& stats=impl_->stats;
    if (!bound.targets) impl_->BindTargets();
    const bool water=p->soft_water&&impl_->surface&&impl_->water_scene_available;
    impl_->BindWaterDepth(water);
    if (water && p->water_color) {
        textures[WaterReflectionSlot]=impl_->reflection_scene;
        textures[WaterExposureSlot]=impl_->reflection_exposure;
    }
    if(water){
        textures[WaterDepthSlot]=impl_->depth_srv;
        textures[WaterPositionSlot]=impl_->position.srv;
    }
    const bool rain=p->uses_rain_map && impl_->surface;
    if (rain) textures[WaterRainView::ForwardSlot]=impl_->water_rain.depth;
    if (p->uses_rain_map) p->resolved_samplers[WaterRainView::SamplerSlot]=rain?impl_->water_rain.sampler:nullptr;
    ID3D11Buffer* rainProjection=rain?impl_->water_rain.projection:nullptr;
    if(!bound.valid || bound.water_rain_projection!=rainProjection){
        ctx->PSSetConstantBuffers(WaterRainView::ConstantsSlot,1,&rainProjection);
        bound.water_rain_projection=rainProjection;
        ++stats.constant_buffer_binds;
    }
    const bool shore=water && p->uses_shore_map;
    if(shore) textures[WaterShoreSlot]=impl_->shore_map;
    const bool direct=water && p->uses_direct_map;
    if(direct) textures[WaterDirectSlot]=impl_->water_direct.depth;
    if(p->uses_direct_map) p->resolved_samplers[WaterDirectSlot]=direct ? impl_->water_direct.sampler : nullptr;
    ID3D11Buffer* direct_constants=direct ? impl_->water_direct.constants : nullptr;
    if(!bound.valid || bound.water_direct_constants!=direct_constants){
        ctx->PSSetConstantBuffers(WaterDirectConstants,1,&direct_constants);
        bound.water_direct_constants=direct_constants;
        ++stats.constant_buffer_binds;
    }
    ID3D11Buffer* shore_transform=shore?impl_->shore_transform:nullptr;
    if(!bound.valid || bound.shore_transform!=shore_transform){
        ctx->PSSetConstantBuffers(WaterShoreConstants,1,&shore_transform);
        bound.shore_transform=shore_transform;
        ++stats.constant_buffer_binds;
    }
    if(p->pixel_program->uses_surface_light && impl_->water_light_pass &&
       (!bound.valid || !bound.water_surface_light) &&
       impl_->water_light_source.key && impl_->water_light_source.read) {
        hr=impl_->BindWaterSurfaceLight();
        if(FAILED(hr))return hr;
    }
    if (!bound.valid||bound.vertex!=v->buffer||bound.stride!=v->stride) {
        const UINT offset=0; ctx->IASetVertexBuffers(0,1,&v->buffer,&v->stride,&offset); bound.vertex=v->buffer; bound.stride=v->stride; ++stats.vertex_buffer_binds;
    }
    if (indexed&&(!bound.valid||bound.index!=i->buffer)) { ctx->IASetIndexBuffer(i->buffer,DXGI_FORMAT_R16_UINT,0); bound.index=i->buffer; ++stats.index_buffer_binds; }
    if (!bound.valid||bound.layout!=p->layout) { ctx->IASetInputLayout(p->layout); bound.layout=p->layout; ++stats.layout_binds; }
    if (!bound.valid||bound.vs!=p->vs) { ctx->VSSetShader(p->vs,nullptr,0); bound.vs=p->vs; ++stats.shader_binds; }
    if (!bound.valid||bound.ps!=p->ps) { ctx->PSSetShader(p->ps,nullptr,0); bound.ps=p->ps; ++stats.shader_binds; }
    const auto topology=strip?D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    if(!bound.valid||bound.topology!=topology){ctx->IASetPrimitiveTopology(topology);bound.topology=topology;++stats.pipeline_state_binds;}
    if (!bound.valid) {
        ctx->GSSetShader(nullptr,nullptr,0); ctx->HSSetShader(nullptr,nullptr,0); ctx->DSSetShader(nullptr,nullptr,0); stats.shader_binds+=3;
        ID3D11Buffer* buffers[]={impl_->constants,impl_->bones}; ctx->VSSetConstantBuffers(0,2,buffers); ctx->PSSetConstantBuffers(0,1,buffers); stats.constant_buffer_binds+=2;
    }
    if (!bound.valid||std::memcmp(bound.textures,textures,sizeof(textures))) { ctx->PSSetShaderResources(0,16,textures); std::memcpy(bound.textures,textures,sizeof(textures)); ++stats.resource_binds; }
    if (!bound.valid||std::memcmp(bound.samplers,p->resolved_samplers,sizeof(bound.samplers))) { ctx->PSSetSamplers(0,16,p->resolved_samplers); std::memcpy(bound.samplers,p->resolved_samplers,sizeof(bound.samplers)); ++stats.sampler_binds; }
    ID3D11RasterizerState* raster=p->raster;ID3D11BlendState* blend=p->blend;
    if(impl_->shadow||impl_->surface||impl_->cull_override){const auto cull=(impl_->shadow||impl_->surface)?impl_->target_pass.cull:impl_->explicit_cull;auto* dev=impl_->device.BorrowedView().device;
        const bool bias = impl_->shadow && impl_->target_pass.near_sun_pcf_bias;
        auto& cached = p->shadow_rasters[bias][cull];
        if (!cached) {
            D3D11_RASTERIZER_DESC desc={};
            p->raster->GetDesc(&desc);
            desc.CullMode=cull==1?D3D11_CULL_NONE:(cull==2?D3D11_CULL_FRONT:D3D11_CULL_BACK);
            if (bias) {
                desc.SlopeScaledDepthBias = ShadowPass::NearSunSlopeBias;
                desc.DepthBiasClamp = ShadowPass::NearSunDepthBiasClamp;
            }
            hr=dev->CreateRasterizerState(&desc,&cached);
            if (FAILED(hr)) return hr;
        }
        raster=cached;
    }
    if(impl_->shadow||impl_->surface){const auto mask=impl_->target_pass.color_write_mask;auto* dev=impl_->device.BorrowedView().device;
        if(!p->shadow_blends[mask]){D3D11_BLEND_DESC desc={};p->blend->GetDesc(&desc);for(UINT i=0;i<3;++i)desc.RenderTarget[i].RenderTargetWriteMask=BYTE(mask);
            hr=dev->CreateBlendState(&desc,&p->shadow_blends[mask]);if(FAILED(hr))return hr;}
        blend=p->shadow_blends[mask];}
    if (!bound.valid||bound.raster!=raster) { ctx->RSSetState(raster); bound.raster=raster; ++stats.pipeline_state_binds; }
    ID3D11DepthStencilState* depth=p->depth;unsigned reference=1;
    if(impl_->rain_classification&&!impl_->shadow&&!impl_->surface)reference|=(d.skinned?2u:0u)|(p->terrain?4u:0u)|(d.rain_surface_flags&0xf0u);
    if(impl_->shadow||impl_->surface){
        const Stencil stencil=impl_->surface?impl_->surface_stencil:Stencil();reference=stencil.reference;
        const std::array<unsigned,8> key={{unsigned(stencil.enabled),stencil.function,stencil.read_mask,stencil.write_mask,stencil.fail,stencil.depth_fail,stencil.pass,0}};
        auto found=p->phase_depths.find(key);
        if(found==p->phase_depths.end()){
            D3D11_DEPTH_STENCIL_DESC desc={};p->depth->GetDesc(&desc);desc.StencilEnable=stencil.enabled;
            desc.StencilReadMask=BYTE(stencil.read_mask);desc.StencilWriteMask=BYTE(stencil.write_mask);
            desc.FrontFace={static_cast<D3D11_STENCIL_OP>(stencil.fail),static_cast<D3D11_STENCIL_OP>(stencil.depth_fail),static_cast<D3D11_STENCIL_OP>(stencil.pass),static_cast<D3D11_COMPARISON_FUNC>(stencil.function)};
            desc.BackFace=desc.FrontFace;ID3D11DepthStencilState* created=nullptr;
            hr=impl_->device.BorrowedView().device->CreateDepthStencilState(&desc,&created);if(FAILED(hr))return hr;
            found=p->phase_depths.emplace(key,created).first;
        }
        depth=found->second;
    }
    if (!bound.valid||bound.depth!=depth||bound.stencil_reference!=reference) { ctx->OMSetDepthStencilState(depth,reference); bound.depth=depth;bound.stencil_reference=reference; ++stats.pipeline_state_binds; }
    if (!bound.valid||bound.blend!=blend) { ctx->OMSetBlendState(blend,nullptr,~0u); bound.blend=blend; ++stats.pipeline_state_binds; }
    bound.valid=true;
    if(indexed)ctx->DrawIndexed(d.index_count,d.first_index,d.base_vertex);else ctx->Draw(count,first); ++stats.draws;
    if (impl_->shadow && impl_->sun_contact_depth && p->opaque_sun_caster && !v->dynamic) {
        auto& transforms=impl_->sun_contact_constants;
        if (transforms.empty() || std::memcmp(&transforms.back(),&constants,sizeof(constants)))
            transforms.push_back(constants);
        impl_->sun_contact_draws.emplace_back();
        auto& draw=impl_->sun_contact_draws.back();
        draw.vertices=v->buffer;
        draw.indices=indexed ? i->buffer : nullptr;
        draw.layout=p->layout;
        draw.vertex_shader=p->vs;
        draw.stride=v->stride;
        draw.count=indexed ? d.index_count : count;
        draw.first=indexed ? d.first_index : first;
        draw.base=d.base_vertex;
        draw.constants_index=UINT(transforms.size()-1);
        draw.topology=topology;
    }
    NativeWorldInvalidateCoreDX11(impl_->core); return S_OK;
}
HRESULT NativeWorldGeometryDX11::EndScene()
{
    HRESULT hr=impl_->Check(); if (FAILED(hr)) return hr;
    if (!impl_->scene||impl_->shadow||impl_->surface) return impl_->Fail(E_UNEXPECTED,"EndScene without BeginScene");
    impl_->InvalidateBindings();
    auto* ctx=impl_->device.BorrowedView().context;
    if (impl_->profile==NativeWorldAlbedoDX11::TransferRGBA8) {
        hr=impl_->CopyProgram(); if (FAILED(hr)) return hr;
        ID3D11ShaderResourceView* empty[16]={}; ctx->PSSetShaderResources(0,16,empty);
        ctx->OMSetRenderTargets(1,&impl_->albedo.rtv,impl_->depth_target);
        ctx->IASetInputLayout(nullptr); ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(impl_->copy_vs,nullptr,0); ctx->PSSetShader(impl_->copy_ps,nullptr,0);
        ctx->PSSetShaderResources(0,1,&impl_->temporary.srv);
        ctx->OMSetDepthStencilState(impl_->copy_depth,1); ctx->OMSetBlendState(impl_->copy_blend,nullptr,~0u); ctx->RSSetState(impl_->copy_raster);
        ctx->Draw(3,0); ctx->PSSetShaderResources(0,16,empty);
    }
    impl_->scene=false; impl_->anisotropy=1;
    NativeWorldSetAnisotropyDX11(impl_->core,1);
    NativeWorldInvalidateCoreDX11(impl_->core); return S_OK;
}
HRESULT NativeWorldGeometryDX11::SuspendScene()
{
    HRESULT hr=impl_->Check();if(FAILED(hr))return hr;
    if(!impl_->scene||impl_->shadow||impl_->surface)return impl_->Fail(E_UNEXPECTED,"SuspendScene requires an active regular scene");
    impl_->scene=false;impl_->anisotropy=1;impl_->InvalidateBindings();
    NativeWorldSetAnisotropyDX11(impl_->core,1);NativeWorldInvalidateCoreDX11(impl_->core);return S_OK;
}
