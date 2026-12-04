#include "NativeCPUAllocation.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeWorldDetailsDX11.h"
#include "NativeDetailPacking.h"
#include "NativeDetailLod.h"
#include "NativeDeviceDX11.h"
#include "NativeDetailShaderTextDX11.h"
#include "NativeRainSurface.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <vector>

ID3D11ShaderResourceView* NativeWorldTextureViewDX11(NativeRenderResourcesDX11&,NativeTextureDX11*,std::uint32_t);
void NativeWorldInvalidateCoreDX11(NativeRenderResourcesDX11&);
void NativeWorldRequireDetailMipsDX11(NativeRenderResourcesDX11&, NativeTextureDX11&);
namespace {
template<class T>void Drop(T*& p){if(p)p->Release();p=nullptr;}
struct Program {
    ID3D11VertexShader* vs[2]={};ID3D11PixelShader* ps=nullptr;ID3D11InputLayout* layout[2]={};
    void Clear(){for(auto*&p:vs)Drop(p);Drop(ps);for(auto*&p:layout)Drop(p);}
};
D3D11_FILTER Filter(const NativeWorldMaterialSet::SamplerState& s){
    using F=native_world_material::Filter;
    if(s.min_filter==F::Anisotropic||s.mag_filter==F::Anisotropic)return D3D11_FILTER_ANISOTROPIC;
    const unsigned mi=s.min_filter==F::Linear,ma=s.mag_filter==F::Linear;
    return D3D11_FILTER((mi<<4)|(ma<<2)|1u); // Blend adjacent atlas levels in both Details passes.
}
}
struct NativeWorldDetailMaterialDX11 {
    const NativeWorldMaterialSet::PassRecord* passes[2]={};
    ID3D11SamplerState* samplers[2]={};
    unsigned anisotropy=0,bias_bits=0;bool sampler_valid=false;
    bool foliage[2]={};
    ~NativeWorldDetailMaterialDX11(){for(auto*&p:samplers)Drop(p);}
};
struct NativeWorldDetailsDX11::Impl {
    NativeDeviceDX11& device;NativeRenderResourcesDX11& core;NativeWorldGeometryDX11& geometry;
    Program programs[2];ID3D11Buffer* vb=nullptr,*ib=nullptr,*instance_vb=nullptr,*world_cb=nullptr,*detail_cb=nullptr;
    ID3D11RasterizerState* raster_none=nullptr,*raster_ccw=nullptr,*raster_near_sun=nullptr;
    ID3D11DepthStencilState* depth[2]={};ID3D11BlendState* blends[16]={};
    std::set<NativeWorldDetailMaterialDX11*> materials;
    struct ModelRecord{
        NativeWorldDetailMaterialDX11* material;
        unsigned vertex_count,index_count,vertex_offset,index_offset;
        MeshCounts far_mesh;
        unsigned far_index_offset;
    };
    std::vector<ModelRecord> models;Target target;
    unsigned instance_capacity=0,uploaded_instances=0;
    bool models_loaded=false,world_dirty=false,detail_dirty=false;
    // Ordinary engine heap allocation need not meet an alignas(16) Frame's
    // alignment on Win32. Keep byte copies for the D3D upload.
    unsigned char world_constants[sizeof(NativeWorldConstantsDX11)]={};
    unsigned char detail_constants[sizeof(Batch)]={};
    unsigned continual_time=0,anisotropy=1,stencil_reference=1;float mip_bias=0;bool active=false;
    Statistics stats;std::string diagnostic;
    Impl(NativeDeviceDX11&d,NativeRenderResourcesDX11&c,NativeWorldGeometryDX11&g):device(d),core(c),geometry(g){}
    HRESULT Fail(HRESULT hr,const char* text){diagnostic=text;return hr;}
    HRESULT Compile(const std::string& source,const char* target,ID3DBlob** result){
        ++stats.shader_compiles;
        return NativeCompileShaderDX11(source,"world","native-details",nullptr,"main",target,
            D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_PACK_MATRIX_ROW_MAJOR,result,diagnostic);
    }
    HRESULT ProgramFor(bool sun){
        auto& p=programs[sun];if(p.ps)return S_OK;
        auto* d=device.BorrowedView().device;if(!d)return Fail(E_UNEXPECTED,"Details requires native device");
        HRESULT hr=S_OK;ID3DBlob* b=nullptr;
        const D3D11_INPUT_ELEMENT_DESC layout[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R16G16B16A16_SINT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"INSTANCE_ROW",0,DXGI_FORMAT_R32G32B32A32_FLOAT,1,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE_ROW",1,DXGI_FORMAT_R32G32B32A32_FLOAT,1,16,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE_ROW",2,DXGI_FORMAT_R32G32B32A32_FLOAT,1,32,D3D11_INPUT_PER_INSTANCE_DATA,1},
            {"INSTANCE_LIGHT",0,DXGI_FORMAT_R32G32_FLOAT,1,48,D3D11_INPUT_PER_INSTANCE_DATA,1}};
        for(unsigned i=0;i<2&&SUCCEEDED(hr);++i){hr=Compile(native_detail_shader::Vertex(i==0,sun),"vs_5_0",&b);
            if(SUCCEEDED(hr))hr=d->CreateVertexShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&p.vs[i]);
            if(SUCCEEDED(hr))hr=d->CreateInputLayout(layout,ARRAYSIZE(layout),b->GetBufferPointer(),b->GetBufferSize(),&p.layout[i]);Drop(b);}
        if(SUCCEEDED(hr))hr=Compile(native_detail_shader::Pixel(sun),"ps_5_0",&b);
        if(SUCCEEDED(hr))hr=d->CreatePixelShader(b->GetBufferPointer(),b->GetBufferSize(),nullptr,&p.ps);Drop(b);
        if(FAILED(hr))p.Clear();return hr;
    }
    HRESULT States(){
        if(world_cb)return S_OK;auto* d=device.BorrowedView().device;if(!d)return E_UNEXPECTED;
        D3D11_BUFFER_DESC cb={};cb.Usage=D3D11_USAGE_DEFAULT;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        cb.ByteWidth=sizeof(NativeWorldConstantsDX11);HRESULT hr=d->CreateBuffer(&cb,nullptr,&world_cb);
        cb.ByteWidth=sizeof(Batch);if(SUCCEEDED(hr))hr=d->CreateBuffer(&cb,nullptr,&detail_cb);
        D3D11_RASTERIZER_DESC r={};r.FillMode=D3D11_FILL_SOLID;r.CullMode=D3D11_CULL_NONE;r.DepthClipEnable=TRUE;
        if(SUCCEEDED(hr))hr=d->CreateRasterizerState(&r,&raster_none);r.CullMode=D3D11_CULL_BACK;
        if(SUCCEEDED(hr))hr=d->CreateRasterizerState(&r,&raster_ccw);
        r.CullMode=D3D11_CULL_NONE;
        r.SlopeScaledDepthBias=NativeWorldGeometryDX11::ShadowPass::NearSunSlopeBias;
        r.DepthBiasClamp=NativeWorldGeometryDX11::ShadowPass::NearSunDepthBiasClamp;
        if(SUCCEEDED(hr))hr=d->CreateRasterizerState(&r,&raster_near_sun);
        for(unsigned i=0;i<2&&SUCCEEDED(hr);++i){D3D11_DEPTH_STENCIL_DESC z={};z.DepthEnable=TRUE;z.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;z.DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
            z.StencilEnable=i==0;z.StencilReadMask=z.StencilWriteMask=255;
            z.FrontFace={D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_KEEP,D3D11_STENCIL_OP_REPLACE,D3D11_COMPARISON_ALWAYS};z.BackFace=z.FrontFace;hr=d->CreateDepthStencilState(&z,&depth[i]);}
        for(unsigned mask=0;mask<16&&SUCCEEDED(hr);++mask){D3D11_BLEND_DESC b={};b.RenderTarget[0].RenderTargetWriteMask=BYTE(mask);hr=d->CreateBlendState(&b,&blends[mask]);}
        if(FAILED(hr)){Drop(world_cb);Drop(detail_cb);Drop(raster_none);Drop(raster_ccw);Drop(raster_near_sun);for(auto*&p:depth)Drop(p);for(auto*&p:blends)Drop(p);}
        return hr;
    }
    HRESULT Samplers(NativeWorldDetailMaterialDX11& m){
        unsigned bits;std::memcpy(&bits,&mip_bias,4);
        if(m.sampler_valid&&m.anisotropy==anisotropy&&m.bias_bits==bits)return S_OK;
        ID3D11SamplerState* pending[2]={};HRESULT hr=S_OK;
        for(unsigned i=0;i<2&&SUCCEEDED(hr);++i){const auto&s=m.passes[i]->sampler_states[0];D3D11_SAMPLER_DESC d={};
            d.Filter=Filter(s);d.AddressU=D3D11_TEXTURE_ADDRESS_MODE(s.address_u);d.AddressV=D3D11_TEXTURE_ADDRESS_MODE(s.address_v);d.AddressW=D3D11_TEXTURE_ADDRESS_MODE(s.address_w);
            d.MipLODBias=mip_bias;d.MaxAnisotropy=anisotropy;d.ComparisonFunc=D3D11_COMPARISON_NEVER;
            d.MaxLOD=D3D11_FLOAT32_MAX;
            hr=device.BorrowedView().device->CreateSamplerState(&d,&pending[i]);}
        if(SUCCEEDED(hr)){for(unsigned i=0;i<2;++i){Drop(m.samplers[i]);m.samplers[i]=pending[i];pending[i]=nullptr;}m.sampler_valid=true;m.anisotropy=anisotropy;m.bias_bits=bits;}
        for(auto*&p:pending)Drop(p);return hr;
    }
};
NativeWorldDetailsDX11::NativeWorldDetailsDX11(NativeDeviceDX11&d,NativeRenderResourcesDX11&c,NativeWorldGeometryDX11&g):impl_(new Impl(d,c,g)){}
NativeWorldDetailsDX11::~NativeWorldDetailsDX11(){Destroy();delete impl_;}
HRESULT NativeWorldDetailsDX11::CreateMaterial(const NativeWorldMaterialSet::PassRecord& wave,const NativeWorldMaterialSet::PassRecord& still,NativeWorldDetailMaterialDX11*& out){
    out=nullptr;const NativeWorldMaterialSet::PassRecord* p[2]={&wave,&still};
    for(unsigned i=0;i<2;++i){const auto& r=*p[i];if(!r.recipe||r.pass>=r.recipe->passes.size())return impl_->Fail(E_INVALIDARG,"Invalid Details material recipe");
        const auto& pass=r.recipe->passes[r.pass];const char* vs=i?"deffer_detail_s_flat":"deffer_detail_w_flat";
        if(pass.vertex_shader!=vs||pass.pixel_shader!="deffer_base_aref_flat"||!r.has_base_sampler||!r.textures[0]||r.state.blend||!r.state.z_test||!r.state.z_write||r.state.alpha_test)
            return impl_->Fail(E_NOTIMPL,"Details authored material is outside the SoC detail flat/aref hardware program contract");
        HRESULT hr=impl_->ProgramFor(r.static_sun);if(FAILED(hr))return hr;
    }
    NativeWorldRequireDetailMipsDX11(impl_->core,*wave.textures[0]);
    if (still.textures[0] != wave.textures[0]) NativeWorldRequireDetailMipsDX11(impl_->core,*still.textures[0]);
    auto* m=new NativeWorldDetailMaterialDX11;m->passes[0]=&wave;m->passes[1]=&still;
    for(unsigned i=0;i<2;++i){
        const auto& pass=p[i]->recipe->passes[p[i]->pass];const char* base=nullptr;
        for(const auto& sampler:pass.samplers)if(sampler.name=="s_base"){base=sampler.texture.c_str();break;}
        m->foliage[i]=native_rain_surface::Foliage(pass.vertex_shader.c_str(),pass.pixel_shader.c_str(),p[i]->state.alpha_test,base);
    }
    impl_->materials.insert(m);out=m;return S_OK;
}
void NativeWorldDetailsDX11::DestroyMaterial(NativeWorldDetailMaterialDX11*& material){
    if(!material)return;auto i=impl_->materials.find(material);if(i!=impl_->materials.end()){delete *i;impl_->materials.erase(i);}material=nullptr;
}
HRESULT NativeWorldDetailsDX11::LoadModels(const Model* models,std::uint32_t count,int(*floor)(float)){
    if(impl_->active||impl_->models_loaded||!floor||(count&&!models))return E_INVALIDARG;
    std::vector<native_detail_packing::Vertex> vertices;std::vector<std::uint16_t> indices;
    std::vector<Impl::ModelRecord> records;
    for(unsigned i=0;i<count;++i){const auto&m=models[i];if(!m.vertices||!m.indices||!m.vertex_count||!m.index_count||m.index_count%3||!impl_->materials.count(m.material))return E_INVALIDARG;
        if(m.vertex_count>UINT_MAX/sizeof(native_detail_packing::Vertex)-vertices.size() ||
           m.index_count>UINT_MAX/sizeof(std::uint16_t)-indices.size())return E_INVALIDARG;
        if(*std::max_element(m.indices,m.indices+m.index_count)>=m.vertex_count)return E_INVALIDARG;
        records.push_back({m.material,m.vertex_count,m.index_count,unsigned(vertices.size()),unsigned(indices.size()),{},0});
        native_detail_packing::Append(m,floor,vertices,indices);}
    for(auto& model:records){
        const auto lod=native_detail_lod::Build(vertices.data()+model.vertex_offset,model.vertex_count,
            indices.data()+model.index_offset,model.index_count);
        if(lod.empty() || lod.size()>UINT_MAX/sizeof(std::uint16_t)-indices.size())continue;
        std::set<std::uint16_t> used(lod.begin(),lod.end());
        model.far_mesh={unsigned(used.size()),unsigned(lod.size()/3)};
        model.far_index_offset=unsigned(indices.size());
        indices.insert(indices.end(),lod.begin(),lod.end());
    }
    auto* d=impl_->device.BorrowedView().device;if(!d)return E_UNEXPECTED;
    ID3D11Buffer* vb=nullptr,*ib=nullptr;HRESULT hr=impl_->States();
    D3D11_BUFFER_DESC desc={};desc.Usage=D3D11_USAGE_IMMUTABLE;desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;desc.ByteWidth=UINT(vertices.size()*20);
    D3D11_SUBRESOURCE_DATA data={vertices.data(),0,0};if(SUCCEEDED(hr)&&count)hr=d->CreateBuffer(&desc,&data,&vb);
    desc.BindFlags=D3D11_BIND_INDEX_BUFFER;desc.ByteWidth=UINT(indices.size()*2);data.pSysMem=indices.data();
    if(SUCCEEDED(hr)&&count)hr=d->CreateBuffer(&desc,&data,&ib);
    if(FAILED(hr)){Drop(vb);Drop(ib);return impl_->Fail(hr,"Details immutable geometry creation failed");}
    impl_->vb=vb;impl_->ib=ib;impl_->models.swap(records);impl_->models_loaded=true;
    impl_->stats.model_vertex_bytes=vertices.size()*sizeof(vertices.front());
    impl_->stats.model_index_bytes=indices.size()*sizeof(indices.front());
    return S_OK;
}
void NativeWorldDetailsDX11::UnloadModels(){
    if(impl_->active)End();
    Drop(impl_->ib);Drop(impl_->vb);Drop(impl_->instance_vb);
    impl_->models.clear();impl_->models_loaded=false;impl_->instance_capacity=impl_->uploaded_instances=0;
    impl_->stats.model_vertex_bytes=impl_->stats.model_index_bytes=impl_->stats.instance_buffer_bytes=0;
}
HRESULT NativeWorldDetailsDX11::Begin(const Frame& frame){
    const auto&t=frame.target;if(impl_->active||!impl_->models_loaded||!t.depth||!t.target_width||!t.target_height||!t.width||!t.height||t.x+t.width>t.target_width||t.y+t.height>t.target_height||t.color_write_mask>15||frame.anisotropy<1||frame.anisotropy>16)return E_INVALIDARG;
    auto* c=impl_->device.BorrowedView().context;if(!c)return E_UNEXPECTED;
    impl_->target=frame.target;std::memcpy(impl_->world_constants,&frame.constants,sizeof(frame.constants));
    const float raster[]={1.f/float(t.width),-1.f/float(t.height)};
    std::memcpy(impl_->world_constants+offsetof(NativeWorldConstantsDX11,raster),raster,sizeof(raster));
    impl_->uploaded_instances=0;impl_->world_dirty=impl_->detail_dirty=true;
    impl_->continual_time=frame.continual_time;impl_->anisotropy=frame.anisotropy;impl_->mip_bias=frame.mip_bias;
    impl_->active=true;ID3D11ShaderResourceView* empty[16]={};c->PSSetShaderResources(0,16,empty);
    c->OMSetRenderTargets(!t.shadow&&impl_->geometry.RainClassificationEnabled()?4:3,t.colors,t.depth);D3D11_VIEWPORT vp={float(t.x),float(t.y),float(t.width),float(t.height),0,1};c->RSSetViewports(1,&vp);
    const unsigned stencil_reference=!t.shadow&&impl_->geometry.RainClassificationEnabled()?9u:1u;impl_->stencil_reference=stencil_reference;
    c->RSSetState(t.shadow && t.near_sun_pcf_bias ? impl_->raster_near_sun : impl_->raster_none);c->OMSetDepthStencilState(impl_->depth[t.shadow],stencil_reference);c->OMSetBlendState(impl_->blends[t.color_write_mask],nullptr,~0u);
    const UINT stride=20,offset=0;c->IASetVertexBuffers(0,1,&impl_->vb,&stride,&offset);c->IASetIndexBuffer(impl_->ib,DXGI_FORMAT_R16_UINT,0);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->GSSetShader(nullptr,nullptr,0);c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    c->VSSetConstantBuffers(0,1,&impl_->world_cb);c->PSSetConstantBuffers(0,1,&impl_->world_cb);c->VSSetConstantBuffers(2,1,&impl_->detail_cb);return S_OK;
}
HRESULT NativeWorldDetailsDX11::UploadInstances(const Instance* instances,std::uint32_t count){
    if(!impl_->active)return E_UNEXPECTED;
    if((count&&!instances)||count>UINT_MAX/sizeof(Instance))return E_INVALIDARG;
    impl_->uploaded_instances=0;
    if(!count)return S_OK;
    const auto view=impl_->device.BorrowedView();
    if(count>impl_->instance_capacity){
        // Grow with the working set; crossing a cell boundary shouldn't force a
        // fresh allocation every time the number of visible tufts increases.
        const unsigned limit=UINT_MAX/sizeof(Instance);
        unsigned capacity=(std::max)(256u,impl_->instance_capacity);
        while(capacity<count)
            capacity=capacity>limit/2 ? count : capacity*2;
        D3D11_BUFFER_DESC desc={};
        desc.ByteWidth=capacity*UINT(sizeof(Instance));
        desc.Usage=D3D11_USAGE_DYNAMIC;desc.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        ID3D11Buffer* pending=nullptr;
        const HRESULT hr=view.device->CreateBuffer(&desc,nullptr,&pending);
        if(FAILED(hr))return impl_->Fail(hr,"Details instance stream creation failed");
        Drop(impl_->instance_vb);impl_->instance_vb=pending;impl_->instance_capacity=capacity;
        impl_->stats.instance_buffer_bytes=desc.ByteWidth;
    }
    D3D11_MAPPED_SUBRESOURCE mapped={};
    const HRESULT hr=view.context->Map(impl_->instance_vb,0,D3D11_MAP_WRITE_DISCARD,0,&mapped);
    if(FAILED(hr))return impl_->Fail(hr,"Details instance stream map failed");
    const UINT bytes=count*UINT(sizeof(Instance));
    std::memcpy(mapped.pData,instances,bytes);
    view.context->Unmap(impl_->instance_vb,0);
    const UINT stride=sizeof(Instance),offset=0;
    view.context->IASetVertexBuffers(1,1,&impl_->instance_vb,&stride,&offset);
    impl_->uploaded_instances=count;
    ++impl_->stats.instance_uploads;impl_->stats.instance_bytes_uploaded+=bytes;
    return S_OK;
}
HRESULT NativeWorldDetailsDX11::SetMaterial(const float (&material)[4]){
    if(!impl_->active)return E_UNEXPECTED;
    auto* dst=impl_->world_constants+offsetof(NativeWorldConstantsDX11,material);
    if(std::memcmp(dst,material,sizeof(material))!=0){std::memcpy(dst,material,sizeof(material));impl_->world_dirty=true;}
    return S_OK;
}
NativeWorldDetailsDX11::MeshCounts NativeWorldDetailsDX11::FarModel(std::uint32_t model) const{
    return model<impl_->models.size()?impl_->models[model].far_mesh:MeshCounts{};
}
HRESULT NativeWorldDetailsDX11::Draw(std::uint32_t model,std::uint32_t element,std::uint32_t first,std::uint32_t count,const Batch& batch,bool far_lod){
    if(!impl_->active||model>=impl_->models.size()||element>1||!count||
       first>impl_->uploaded_instances||count>impl_->uploaded_instances-first)return E_INVALIDARG;
    const auto&m=impl_->models[model];auto* material=m.material;if(!impl_->materials.count(material))return E_INVALIDARG;
    const auto& pass=*material->passes[element];HRESULT hr=impl_->Samplers(*material);if(FAILED(hr))return hr;
    auto* c=impl_->device.BorrowedView().context;
    const unsigned stencil_reference=!impl_->target.shadow&&impl_->geometry.RainClassificationEnabled()?
        9u|(material->foliage[element]?16u:0u):1u;
    if(stencil_reference!=impl_->stencil_reference){c->OMSetDepthStencilState(impl_->depth[impl_->target.shadow],stencil_reference);impl_->stencil_reference=stencil_reference;}
    if(impl_->world_dirty){
        c->UpdateSubresource(impl_->world_cb,0,nullptr,impl_->world_constants,0,0);
        ++impl_->stats.constant_uploads;impl_->world_dirty=false;
    }
    if(impl_->detail_dirty||std::memcmp(&batch,impl_->detail_constants,sizeof(batch))!=0){
        c->UpdateSubresource(impl_->detail_cb,0,nullptr,&batch,0,0);
        std::memcpy(impl_->detail_constants,&batch,sizeof(batch));
        ++impl_->stats.constant_uploads;impl_->detail_dirty=false;
    }
    const auto&p=impl_->programs[pass.static_sun];c->VSSetShader(p.vs[element],nullptr,0);c->PSSetShader(p.ps,nullptr,0);c->IASetInputLayout(p.layout[element]);
    auto* texture=NativeWorldTextureViewDX11(impl_->core,pass.textures[0],impl_->continual_time);c->PSSetShaderResources(0,1,&texture);c->PSSetSamplers(0,1,&material->samplers[element]);
    const bool use_far=far_lod && m.far_mesh.triangles;
    const unsigned index_count=use_far?3*m.far_mesh.triangles:m.index_count;
    const unsigned index_offset=use_far?m.far_index_offset:m.index_offset;
    c->DrawIndexedInstanced(index_count,count,index_offset,INT(m.vertex_offset),first);
    ++impl_->stats.draws;impl_->stats.instances+=count;
    impl_->stats.vertices+=std::uint64_t(count)*(use_far?m.far_mesh.vertices:m.vertex_count);
    impl_->stats.triangles+=std::uint64_t(count)*(index_count/3);return S_OK;
}
HRESULT NativeWorldDetailsDX11::End(){if(!impl_->active)return E_UNEXPECTED;auto* c=impl_->device.BorrowedView().context;
    ID3D11Buffer* empty=nullptr;const UINT zero=0;c->IASetVertexBuffers(1,1,&empty,&zero,&zero);
    c->RSSetState(impl_->raster_ccw);impl_->active=false;impl_->geometry.InvalidateBindings();NativeWorldInvalidateCoreDX11(impl_->core);return S_OK;}
void NativeWorldDetailsDX11::Destroy(){UnloadModels();for(auto*m:impl_->materials)delete m;impl_->materials.clear();for(auto&p:impl_->programs)p.Clear();
    Drop(impl_->world_cb);Drop(impl_->detail_cb);Drop(impl_->raster_none);Drop(impl_->raster_ccw);Drop(impl_->raster_near_sun);for(auto*&p:impl_->depth)Drop(p);for(auto*&p:impl_->blends)Drop(p);}
NativeWorldDetailsDX11::Statistics NativeWorldDetailsDX11::ReadStatistics()const{return impl_->stats;}
const char* NativeWorldDetailsDX11::LastDiagnostic()const{return impl_->diagnostic.c_str();}
