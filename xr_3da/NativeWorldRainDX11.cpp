#include "NativeCPUAllocation.h"
#include "NativeWorldRainDX11.h"
#include "NativeRainMath.h"
#include "NativeWaterFootprint.h"
#include "NativeWaterImpactGrid.h"
#include "NativeWaterImpactSurface.h"
#include "NativeDeviceDX11.h"
#include "NativeShaderCompilerDX11.h"
#include <d3d11.h>
#include <cstring>
#include <cmath>
#include <string>

namespace
{
// Published only after the complete level index is built. Worker-side bullet
// queries take ownership of that immutable snapshot until their query returns.
std::shared_ptr<const native_water::ImpactGrid> impactGrid;
template<class T> void Release(T*& p) { if(p)p->Release();p=nullptr; }
struct Constants
{
    float eye_to_world[16],eye_to_rain[16],world_to_eye[16];
    float weather[4],limits[4],dimensions[4],wind[4],projection[4];
    float water_origin[2],water_inverse_cell,water_pad;
    unsigned water_cells[2],water_pad2[2];
};
static_assert(sizeof(Constants)==304,"rain constant buffer layout");
static_assert(sizeof(native_rain::WaterTriangle)==92,"water triangle shader layout");
bool Finite(const float* p,unsigned count)
{ for(unsigned i=0;i<count;++i)if(!std::isfinite(p[i]))return false;return true; }
}

struct NativeWorldRainDX11::Impl
{
    NativeDeviceDX11& owner;NativeDeviceDX11::View device;
    ID3D11VertexShader* vertex=nullptr;
    ID3D11PixelShader* patch=nullptr,*apply=nullptr;
    ID3D11Buffer* constants=nullptr,*exposure_projection=nullptr;
    ID3D11SamplerState* compare=nullptr,*linear=nullptr,*flow_linear=nullptr;
    ID3D11DepthStencilState* no_depth=nullptr;
    ID3D11RasterizerState* raster=nullptr;
    ID3D11BlendState* opaque=nullptr,*wet_blend=nullptr;
    ID3D11Texture2D* shadow=nullptr,*layer=nullptr,*coat=nullptr;
    ID3D11DepthStencilView* shadow_target=nullptr;
    ID3D11ShaderResourceView* shadow_view=nullptr,*layer_view=nullptr,*coat_view=nullptr;
    ID3D11ShaderResourceView* water_cells=nullptr,*water_triangles=nullptr;
    float water_x=0,water_z=0,water_inverse_cell=0;
    float water_min_y=0,water_max_y=0;
    unsigned water_width=0,water_height=0;
    ID3D11RenderTargetView* layer_target=nullptr,*coat_target=nullptr;
    unsigned width=0,height=0;
    std::uint64_t generation=0;
    bool initialized=false,shadow_ready=false,coat_ready=false;
    bool has_puddle_water=false;
    std::uint32_t coat_frame=0;
    Statistics stats;std::string error;
    explicit Impl(NativeDeviceDX11& d):owner(d){}
    ~Impl(){Destroy();}
    HRESULT Fail(HRESULT hr,const char* text){error=text;return hr;}
    HRESULT CheckDevice()
    {
        device=owner.BorrowedView();
        if(!device.device||!device.context)return Fail(E_UNEXPECTED,"Rain requires a live native device");
        if(generation&&generation!=device.device_generation)return Fail(DXGI_ERROR_DEVICE_REMOVED,"Rain owner survived device replacement");
        return S_OK;
    }
    void Unbind()
    {
        if(!device.context)return;
        ID3D11ShaderResourceView* none[16]={};
        device.context->PSSetShaderResources(0,16,none);
        device.context->OMSetRenderTargets(0,nullptr,nullptr);
    }
    void ReleaseLayer()
    {
        coat_ready=false;
        Release(coat_view);Release(coat_target);Release(coat);
        Release(layer_view);Release(layer_target);Release(layer);width=height=0;
    }
    void ReleaseTargets()
    {
        if(layer||shadow){device=owner.BorrowedView();Unbind();}
        ReleaseLayer();Release(exposure_projection);Release(shadow_view);Release(shadow_target);Release(shadow);shadow_ready=false;
    }
    void Destroy()
    {
        Release(water_cells);Release(water_triangles);
        ReleaseTargets();Release(vertex);Release(patch);Release(apply);Release(constants);
        Release(compare);Release(linear);Release(flow_linear);Release(no_depth);Release(raster);Release(opaque);Release(wet_blend);
        generation=0;initialized=false;
    }
    HRESULT ImmutableView(const void* bytes, size_t count, unsigned stride, ID3D11ShaderResourceView** view)
    {
        if (count>UINT_MAX/stride) return E_INVALIDARG;
        D3D11_BUFFER_DESC desc={};
        desc.ByteWidth=UINT(count*stride);desc.Usage=D3D11_USAGE_IMMUTABLE;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;desc.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        desc.StructureByteStride=stride;
        D3D11_SUBRESOURCE_DATA source={bytes,0,0};
        ID3D11Buffer* buffer=nullptr;
        HRESULT hr=device.device->CreateBuffer(&desc,&source,&buffer);
        if (SUCCEEDED(hr)) {
            D3D11_SHADER_RESOURCE_VIEW_DESC srv={};
            srv.Format=DXGI_FORMAT_UNKNOWN;srv.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
            srv.Buffer.NumElements=UINT(count);
            hr=device.device->CreateShaderResourceView(buffer,&srv,view);
        }
        Release(buffer);return hr;
    }
    HRESULT Compile(const char* name,const char* profile,ID3DBlob** code)
    {
        ++stats.shader_compiles;
        return NativeCompileShaderDX11(std::string("#include \"rain/")+name+"\"\n","lighting",name,
            nullptr,"main",profile,D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_PACK_MATRIX_ROW_MAJOR,code,error);
    }
    HRESULT Initialize()
    {
        if(initialized)return S_OK;
        HRESULT hr=CheckDevice();if(FAILED(hr))return hr;
        generation=device.device_generation;ID3DBlob* code=nullptr;
        hr=Compile("fullscreen.vs","vs_5_0",&code);
        if(SUCCEEDED(hr))hr=device.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&vertex);Release(code);
        if(SUCCEEDED(hr))hr=Compile("patch.ps","ps_5_0",&code);
        if(SUCCEEDED(hr))hr=device.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&patch);Release(code);
        if(SUCCEEDED(hr))hr=Compile("apply.ps","ps_5_0",&code);
        if(SUCCEEDED(hr))hr=device.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&apply);Release(code);
        D3D11_BUFFER_DESC bd={};bd.ByteWidth=sizeof(Constants);bd.Usage=D3D11_USAGE_DYNAMIC;
        bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(SUCCEEDED(hr))hr=device.device->CreateBuffer(&bd,nullptr,&constants);
        D3D11_SAMPLER_DESC sd={};sd.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;sd.MaxLOD=0;sd.MaxAnisotropy=1;
        if(SUCCEEDED(hr))hr=device.device->CreateSamplerState(&sd,&compare);
        sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;sd.ComparisonFunc=D3D11_COMPARISON_ALWAYS;
        if(SUCCEEDED(hr))hr=device.device->CreateSamplerState(&sd,&linear);
        // Splash atlas must clamp at mip0; the independent authored flow map
        // repeats spatially and keeps its mip chain for distant walls.
        sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_WRAP;
        sd.MaxLOD=D3D11_FLOAT32_MAX;
        if(SUCCEEDED(hr))hr=device.device->CreateSamplerState(&sd,&flow_linear);
        D3D11_DEPTH_STENCIL_DESC dd={};dd.DepthEnable=FALSE;dd.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ZERO;dd.DepthFunc=D3D11_COMPARISON_ALWAYS;
        if(SUCCEEDED(hr))hr=device.device->CreateDepthStencilState(&dd,&no_depth);
        D3D11_RASTERIZER_DESC rd={};rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
        if(SUCCEEDED(hr))hr=device.device->CreateRasterizerState(&rd,&raster);
        D3D11_BLEND_DESC blend={};blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        if(SUCCEEDED(hr))hr=device.device->CreateBlendState(&blend,&opaque);
        blend.IndependentBlendEnable=TRUE;
        blend.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        auto& color=blend.RenderTarget[1];color.BlendEnable=TRUE;
        color.SrcBlend=D3D11_BLEND_DEST_COLOR;color.DestBlend=D3D11_BLEND_ZERO;color.BlendOp=D3D11_BLEND_OP_ADD;
        color.SrcBlendAlpha=D3D11_BLEND_ONE;color.DestBlendAlpha=D3D11_BLEND_ONE;color.BlendOpAlpha=D3D11_BLEND_OP_MAX;
        color.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        // A dedicated wet terrain mask shares Apply; no extra fullscreen pass.
        blend.RenderTarget[2].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED;
        if(SUCCEEDED(hr))hr=device.device->CreateBlendState(&blend,&wet_blend);
        if(FAILED(hr)){if(error.empty())error="Rain pipeline creation failed";Destroy();return hr;}
        initialized=true;return S_OK;
    }
    HRESULT EnsureShadow()
    {
        if(shadow)return S_OK;
        D3D11_TEXTURE2D_DESC td={};td.Width=td.Height=ShadowSize;td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
        td.Format=DXGI_FORMAT_R32_TYPELESS;td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr=device.device->CreateTexture2D(&td,nullptr,&shadow);
        D3D11_DEPTH_STENCIL_VIEW_DESC dd={};dd.Format=DXGI_FORMAT_D32_FLOAT;dd.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        if(SUCCEEDED(hr))hr=device.device->CreateDepthStencilView(shadow,&dd,&shadow_target);
        D3D11_SHADER_RESOURCE_VIEW_DESC sd={};sd.Format=DXGI_FORMAT_R32_FLOAT;sd.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sd.Texture2D.MipLevels=1;
        if(SUCCEEDED(hr))hr=device.device->CreateShaderResourceView(shadow,&sd,&shadow_view);
        D3D11_BUFFER_DESC projection={};
        projection.ByteWidth=8*sizeof(float);projection.Usage=D3D11_USAGE_DEFAULT;projection.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(SUCCEEDED(hr))hr=device.device->CreateBuffer(&projection,nullptr,&exposure_projection);
        if(FAILED(hr)){ReleaseTargets();return Fail(hr,"Rain exposure depth allocation failed");}
        ++stats.shadow_creates;return S_OK;
    }
    HRESULT Resize(unsigned w,unsigned h)
    {
        if(width==w&&height==h)return S_OK;
        Unbind();ReleaseLayer();D3D11_TEXTURE2D_DESC td={};td.Width=w;td.Height=h;
        td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;td.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        td.Usage=D3D11_USAGE_DEFAULT;td.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr=device.device->CreateTexture2D(&td,nullptr,&layer);
        if(SUCCEEDED(hr))hr=device.device->CreateRenderTargetView(layer,nullptr,&layer_target);
        if(SUCCEEDED(hr))hr=device.device->CreateShaderResourceView(layer,nullptr,&layer_view);
        td.Format=DXGI_FORMAT_R8_UNORM;
        if(SUCCEEDED(hr))hr=device.device->CreateTexture2D(&td,nullptr,&coat);
        if(SUCCEEDED(hr))hr=device.device->CreateRenderTargetView(coat,nullptr,&coat_target);
        if(SUCCEEDED(hr))hr=device.device->CreateShaderResourceView(coat,nullptr,&coat_view);
        if(FAILED(hr)){ReleaseLayer();return Fail(hr,"Rain layer allocation failed");}
        width=w;height=h;++stats.layer_creates;return S_OK;
    }
    void State(ID3D11PixelShader* ps,ID3D11BlendState* blend)
    {
        auto* c=device.context;D3D11_VIEWPORT vp={0,0,float(width),float(height),0,1};
        c->RSSetViewports(1,&vp);c->RSSetState(raster);c->OMSetDepthStencilState(no_depth,0);c->OMSetBlendState(blend,nullptr,~0u);
        c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        c->VSSetShader(vertex,nullptr,0);c->PSSetShader(ps,nullptr,0);
        c->GSSetShader(nullptr,nullptr,0);c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
        c->PSSetConstantBuffers(0,1,&constants);ID3D11SamplerState* samplers[]={compare,linear,flow_linear};c->PSSetSamplers(0,3,samplers);
    }
};

NativeWorldRainDX11::NativeWorldRainDX11(NativeDeviceDX11& d):impl_(new Impl(d)){}
NativeWorldRainDX11::~NativeWorldRainDX11(){ReleaseLevelWater();delete impl_;}
NativeLevelWaterViewDX11 NativeWorldRainDX11::BorrowedLevelWater() const
{
    const auto& p=*impl_;
    return {p.water_cells,p.water_triangles,p.water_x,p.water_z,p.water_inverse_cell,
            p.water_min_y,p.water_max_y,p.water_width,p.water_height};
}
void NativeWorldRainDX11::ReleaseLevelWater()
{
    auto& p=*impl_;
    std::atomic_store(&impactGrid,std::shared_ptr<const native_water::ImpactGrid>{});
    Release(p.water_cells);Release(p.water_triangles);
    p.water_width=p.water_height=0;
}
HRESULT NativeWorldRainDX11::SetLevelWater(const std::vector<native_rain::WaterTriangle>& triangles,
                                          const std::vector<native_rain::WaterTriangle>& bed)
{
    ReleaseLevelWater();
    if (triangles.empty()) return S_OK;
    auto& p=*impl_;
    HRESULT hr=p.CheckDevice();if (FAILED(hr)) return hr;
    native_rain::WaterGrid grid(triangles);
    hr=p.ImmutableView(grid.lookup.data(),grid.lookup.size(),sizeof(unsigned),&p.water_cells);
    if (SUCCEEDED(hr))
        hr=p.ImmutableView(triangles.data(),triangles.size(),sizeof(triangles[0]),&p.water_triangles);
    if (FAILED(hr)) { ReleaseLevelWater();return p.Fail(hr,"Level water footprint allocation failed"); }
    p.water_x=grid.x;p.water_z=grid.z;p.water_inverse_cell=grid.inverse_cell;
    p.water_width=grid.width;p.water_height=grid.height;
    p.water_min_y=p.water_max_y=triangles.front().p[0].y;
    for(const auto& tri:triangles) for(const auto& vertex:tri.p){
        p.water_min_y=(std::min)(p.water_min_y,vertex.y);
        p.water_max_y=(std::max)(p.water_max_y,vertex.y);
    }
    std::shared_ptr<const native_water::ImpactGrid> ready=std::make_shared<native_water::ImpactGrid>(grid,triangles,bed);
    std::atomic_store(&impactGrid,ready);
    return S_OK;
}
bool NativeWorldRainDX11::StepWaterHeight(float x,float y,float z,float& surfaceY) const
{
    return native_water::FootHeight(x,y,z,surfaceY);
}
bool native_water::FootHeight(float x,float y,float z,float& surfaceY)
{
    const auto grid=std::atomic_load(&impactGrid);
    return grid && grid->FootHeight({x,y,z},surfaceY);
}
bool native_water::ImpactSubmerged(float x,float y,float z)
{
    const auto grid=std::atomic_load(&impactGrid);float surface;
    return grid && grid->SurfaceAbove({x,y,z},surface,.001);
}
bool native_water::GrenadeSurfaceHeight(float x,float y,float z,float& surfaceY)
{
    const auto grid=std::atomic_load(&impactGrid);
    return grid && grid->SurfaceAbove({x,y,z},surfaceY,0.,true);
}
bool native_water::ImpactSurfaceAbove(float x,float y,float z,float& surfaceY)
{
    const auto grid=std::atomic_load(&impactGrid);
    return grid && grid->SurfaceAbove({x,y,z},surfaceY,-.001);
}
unsigned native_water::ImpactTrace(const native_water_impact::Vec3& from,const native_water_impact::Vec3& to,
                                  native_water_impact::Span* spans,unsigned capacity)
{
    const auto grid=std::atomic_load(&impactGrid);
    return grid ? grid->Trace(from,to,spans,capacity) : 0;
}
HRESULT NativeWorldRainDX11::PrepareShadow()
{
    auto& p=*impl_;p.shadow_ready=false;p.coat_ready=false;
    HRESULT hr=p.CheckDevice();if(SUCCEEDED(hr))hr=p.Initialize();if(SUCCEEDED(hr))hr=p.EnsureShadow();if(FAILED(hr))return hr;
    p.Unbind();p.device.context->ClearDepthStencilView(p.shadow_target,D3D11_CLEAR_DEPTH,1,0);
    ++p.stats.shadow_clears;p.shadow_ready=true;return S_OK;
}
ID3D11DepthStencilView* NativeWorldRainDX11::BorrowedShadowTarget()const{return impl_->shadow_target;}
NativeWorldGeometryDX11::WaterRainView NativeWorldRainDX11::WaterExposure(const float (&projection)[8])
{
    auto& p=*impl_;
    if(!p.shadow_ready) return {};
    p.device.context->UpdateSubresource(p.exposure_projection,0,nullptr,projection,0,0);
    return {p.shadow_view,p.compare,p.exposure_projection};
}
HRESULT NativeWorldRainDX11::Apply(const Frame& frame,const NativeWorldGeometryDX11::Targets& g,ID3D11ShaderResourceView* splash_atlas,ID3D11ShaderResourceView* flowing)
{
    auto& p=*impl_;p.coat_ready=false;
    if(!std::isfinite(frame.puddle_water) || frame.puddle_water<0 || frame.puddle_water>1)
        return p.Fail(E_INVALIDARG,"Invalid puddle water level");
    if(frame.wetness<=0 && frame.puddle_water<=MinPuddleWater
        && native_rain::EffectiveRain(frame.rain_density)<=0 && !frame.object_wetness_active)return S_FALSE;
    if((frame.object_wetness_active&&!g.object_wetness)||!p.shadow_ready||!g.width||!g.height||!g.position||!g.normal||!g.albedo||!g.depth||!g.stencil||!g.normal_target||!g.albedo_target||!splash_atlas||!flowing||
       !Finite(frame.eye_to_world,16)||!Finite(frame.eye_to_rain,16)||!Finite(frame.world_to_eye,16)||!Finite(frame.wind,2)||!native_rain::ValidProjection(frame.projection)||
       !std::isfinite(frame.wetness)||frame.wetness>1||!std::isfinite(frame.rain_density)||frame.rain_density<0||frame.rain_density>1||
       !std::isfinite(frame.time)||!std::isfinite(frame.fade_start)||!std::isfinite(frame.fade_end)||frame.fade_start<0||frame.fade_end<=frame.fade_start||
       !std::isfinite(frame.depth_bias)||frame.depth_bias<0||!std::isfinite(frame.receiver_offset)||frame.receiver_offset<0)
        return p.Fail(E_INVALIDARG,"Invalid rain frame or borrowed G-buffer");
    HRESULT hr=p.CheckDevice();if(SUCCEEDED(hr))hr=p.Resize(g.width,g.height);if(FAILED(hr))return hr;
    Constants data={};std::memcpy(data.eye_to_world,frame.eye_to_world,64);std::memcpy(data.eye_to_rain,frame.eye_to_rain,64);
    std::memcpy(data.world_to_eye,frame.world_to_eye,64);
    data.weather[0]=frame.wetness;data.weather[1]=native_rain::EffectiveRain(frame.rain_density);data.weather[2]=frame.time;data.weather[3]=frame.depth_bias;
    data.limits[0]=frame.fade_start;data.limits[1]=frame.fade_end;data.limits[2]=0;data.limits[3]=1.f/ShadowSize;
    data.dimensions[0]=float(g.width);data.dimensions[1]=float(g.height);data.dimensions[2]=frame.receiver_offset;
    data.dimensions[3]=frame.puddle_water;
    data.water_origin[0]=p.water_x;data.water_origin[1]=p.water_z;data.water_inverse_cell=p.water_inverse_cell;
    data.water_cells[0]=p.water_width;data.water_cells[1]=p.water_height;
    data.wind[0]=frame.wind[0];data.wind[1]=frame.wind[1];std::memcpy(data.projection,frame.projection,16);
    D3D11_MAPPED_SUBRESOURCE mapped={};hr=p.device.context->Map(p.constants,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
    if(FAILED(hr))return p.Fail(hr,"Rain constants upload failed");
    std::memcpy(mapped.pData,&data,sizeof(data));p.device.context->Unmap(p.constants,0);
    p.Unbind();p.device.context->OMSetRenderTargets(1,&p.layer_target,nullptr);p.State(p.patch,p.opaque);
    ID3D11ShaderResourceView* inputs[]={g.position,g.normal,g.albedo,g.depth,p.shadow_view,nullptr,splash_atlas,flowing,g.stencil,g.object_wetness,p.water_cells,p.water_triangles};
    p.device.context->PSSetShaderResources(0,12,inputs);p.device.context->Draw(3,0);++p.stats.patch_draws;
    p.Unbind();const float zero[4]={};p.device.context->ClearRenderTargetView(p.coat_target,zero);
    ID3D11RenderTargetView* targets[]={g.normal_target,g.albedo_target,p.coat_target};
    p.device.context->OMSetRenderTargets(3,targets,nullptr);p.State(p.apply,p.wet_blend);
    p.device.context->PSSetShaderResources(3,1,&g.depth);
    p.device.context->PSSetShaderResources(5,1,&p.layer_view);p.device.context->PSSetShaderResources(8,1,&g.stencil);
    p.device.context->Draw(3,0);++p.stats.apply_draws;
    p.Unbind();p.shadow_ready=false;p.coat_frame=frame.frame_id;p.coat_ready=true;
    p.has_puddle_water=frame.puddle_water>MinPuddleWater;return S_OK;
}
void NativeWorldRainDX11::InvalidateCoat(){impl_->coat_ready=false;}
ID3D11ShaderResourceView* NativeWorldRainDX11::BorrowedCoat(std::uint32_t frame_id,unsigned width,unsigned height)const
{
    const auto& p=*impl_;const auto current=p.owner.BorrowedView();
    if(!p.coat_ready||p.coat_frame!=frame_id||p.width!=width||p.height!=height||
       !current.device||!current.context||current.device_generation!=p.generation)return nullptr;
    return p.coat_view;
}
ID3D11ShaderResourceView* NativeWorldRainDX11::BorrowedPuddleLayer(std::uint32_t frame_id,unsigned width,unsigned height)const
{
    return impl_->has_puddle_water && BorrowedCoat(frame_id,width,height) ? impl_->layer_view : nullptr;
}
void NativeWorldRainDX11::ReleaseTargets(){impl_->ReleaseTargets();}
const char* NativeWorldRainDX11::LastDiagnostic()const{return impl_->error.c_str();}
NativeWorldRainDX11::Statistics NativeWorldRainDX11::ReadStatistics()const{return impl_->stats;}
