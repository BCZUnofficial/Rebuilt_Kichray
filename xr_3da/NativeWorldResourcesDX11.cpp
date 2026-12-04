#include "stdafx.h"
#include "NativeWorldResourcesDX11.h"
#include "NativeRenderResourcesDX11.h"
#include <cstring>
#include <map>
#include <memory>

namespace nm=native_world_material;
namespace
{
void U32(std::string& s,std::uint32_t v){for(unsigned i=0;i<4;++i)s.push_back(char(v>>(8*i)));}
void String(std::string& s,const std::string& v){U32(s,u32(v.size()));s+=v;}
std::string LayoutKey(const native_model::VertexBuffer& v)
{
    std::string key;U32(key,v.stride);U32(key,u32(v.declaration.size()));
    for(const auto& e:v.declaration){U32(key,e.stream);U32(key,e.offset);U32(key,unsigned(e.type));U32(key,e.method);U32(key,unsigned(e.semantic));U32(key,e.index);}
    return key;
}
bool Layout(const native_model::VertexBuffer& data,std::vector<NativeWorldVertexElementDX11>& elements,std::string& error)
{
    for(const auto& e:data.declaration) {
        if(e.stream!=0||e.method!=0){error="source geometry needs a separate multi-stream/declaration-method path";return false;}
        elements.push_back({e.offset,NativeWorldVertexTypeDX11(e.type),NativeWorldSemanticDX11(e.semantic),e.index});
    }
    return true;
}
}
struct NativeWorldSurfaceDX11
{
    NativeWorldProgramDX11* program=nullptr;
    NativeTextureDX11* textures[16]={};
    std::uint64_t owner_identity=0;
};
struct NativeWorldResourcesDX11::Impl
{
    NativeWorldGeometryDX11& gpu;
    bool hardware_shadow=true;
    struct VB {std::shared_ptr<const native_model::VertexBuffer> source;NativeWorldVertexBufferDX11* gpu=nullptr;};
    struct IB {std::shared_ptr<const native_model::IndexBuffer> source;NativeWorldIndexBufferDX11* gpu=nullptr;};
    std::map<const native_model::VertexBuffer*,VB> vertices;
    std::map<const native_model::IndexBuffer*,IB> indices;
    std::map<std::string,NativeWorldProgramDX11*> programs;
    std::map<std::string,NativeWorldSurfaceDX11> surfaces;
    explicit Impl(NativeWorldGeometryDX11& g):gpu(g){}
    void Clear()
    {
        // Unbinds/destruction are explicit owner operations. The geometry service
        // releases its device context references on its own target/frame boundary.
        // Textures are borrowed from the longer-lived canonical CPU material
        // registry. Do not independently acquire/release or resolve their names.
        surfaces.clear();
        for(auto& p:programs)gpu.DestroyProgram(p.second);programs.clear();
        for(auto& v:vertices)gpu.DestroyVertexBuffer(v.second.gpu);vertices.clear();
        for(auto& i:indices)gpu.DestroyIndexBuffer(i.second.gpu);indices.clear();
    }
};
NativeWorldResourcesDX11::NativeWorldResourcesDX11(NativeWorldGeometryDX11& g,NativeRenderResourcesDX11&):impl_(new Impl(g)){}
NativeWorldResourcesDX11::~NativeWorldResourcesDX11(){Clear();delete impl_;}
void NativeWorldResourcesDX11::SetHardwareShadow(bool enabled)
{R_ASSERT(impl_->programs.empty());impl_->hardware_shadow=enabled;}
void NativeWorldResourcesDX11::Clear(){impl_->Clear();}
void NativeWorldResourcesDX11::ForgetMaterialOwner(std::uint64_t owner)
{
    impl_->gpu.InvalidateBindings();
    for(auto i=impl_->surfaces.begin();i!=impl_->surfaces.end();)
        if(i->second.owner_identity==owner)i=impl_->surfaces.erase(i);else ++i;
}
void NativeWorldResourcesDX11::CollectUnusedMeshes()
{
    for(auto i=impl_->vertices.begin();i!=impl_->vertices.end();)
        if(i->second.source.use_count()==1){impl_->gpu.DestroyVertexBuffer(i->second.gpu);i=impl_->vertices.erase(i);}else ++i;
    for(auto i=impl_->indices.begin();i!=impl_->indices.end();)
        if(i->second.source.use_count()==1){impl_->gpu.DestroyIndexBuffer(i->second.gpu);i=impl_->indices.erase(i);}else ++i;
}
bool NativeWorldResourcesDX11::Mesh(const native_model::Mesh& mesh,NativeWorldMeshBindingDX11& out,std::string& error)
{
    out={};error.clear();
    if(!mesh.vertices||!mesh.indices){error="native mesh requires explicit vertex/index data";return false;}
    auto v=impl_->vertices.find(mesh.vertices.get());
    if(v==impl_->vertices.end()) {
        std::vector<NativeWorldVertexElementDX11> elements;if(!Layout(*mesh.vertices,elements,error))return false;
        NativeWorldVertexLayoutDX11 layout={elements.data(),u32(elements.size()),mesh.vertices->stride};
        Impl::VB record;record.source=mesh.vertices;
        const HRESULT hr=impl_->gpu.CreateVertexBuffer(mesh.vertices->bytes.data(),mesh.vertices->bytes.size(),layout,record.gpu);
        if(FAILED(hr)){error=impl_->gpu.LastDiagnostic();return false;}
        v=impl_->vertices.emplace(mesh.vertices.get(),record).first;
    }
    out.vertices=v->second.gpu;
    return Indices(mesh.indices,out.indices,error);
}
bool NativeWorldResourcesDX11::Indices(const std::shared_ptr<const native_model::IndexBuffer>& source,
    NativeWorldIndexBufferDX11*& out,std::string& error)
{
    out=nullptr;error.clear();if(!source){error="native mesh requires explicit index data";return false;}
    auto i=impl_->indices.find(source.get());
    if(i==impl_->indices.end()) {
        Impl::IB record;record.source=source;
        const HRESULT hr=impl_->gpu.CreateIndexBuffer(source->indices.data(),u32(source->indices.size()),record.gpu);
        if(FAILED(hr)){error=impl_->gpu.LastDiagnostic();return false;}
        i=impl_->indices.emplace(source.get(),record).first;
    }
    out=i->second.gpu;return true;
}
bool NativeWorldResourcesDX11::Surface(const NativeWorldMaterialSet::PassRecord& pass,
    const native_model::VertexBuffer& source,NativeWorldVertexBufferDX11& buffer,
    const NativeWorldSurfaceDX11*& out,std::string& error)
{
    out=nullptr;error.clear();if(!pass.recipe||pass.pass>=pass.recipe->passes.size()){error="missing canonical source material pass";return false;}
    const auto& recipe=pass.recipe->passes[pass.pass];
    if(recipe.screen!=nm::Pass::ScreenEquation::None&&recipe.screen_matrix!="$null"&&!recipe.screen_matrix.empty()){
        error="authored ScreenSet texture matrix requires its native transform consumer";return false;}
    NativeWorldProgramDescDX11 d={};d.vertex_shader=recipe.vertex_shader.c_str();d.pixel_shader=recipe.pixel_shader.c_str();d.skin=NativeWorldSkinDX11(pass.skin);d.static_sun=pass.static_sun;
    d.hardware_shadow=impl_->hardware_shadow;
    d.water_profile=pass.water_profile;
    d.screen=NativeWorldScreenEquationDX11(recipe.screen);d.fog=pass.state.fog;d.lighting=pass.state.lighting;
    // Source keeps ZENABLE on; bZTest only changes ZFUNC to ALWAYS.
    const auto& s=pass.state;d.state={true,s.z_write,s.blend,s.alpha_test,s.z_test?4u:8u,
        u32(s.blend_source),u32(s.blend_destination),1,5,s.alpha_ref,3,15};
    for(unsigned slot=0;slot<16;++slot) {
        const auto& sampler=pass.sampler_states[slot];
        // SimulatorStates::record maps anisotropic MAG to linear. Keep the
        // original value only in the CPU material's source identity.
        const auto mag=sampler.mag_filter==nm::Filter::Anisotropic?nm::Filter::Linear:sampler.mag_filter;
        d.samplers[slot]={u32(sampler.address_u),u32(sampler.address_v),u32(sampler.address_w),
            u32(sampler.min_filter),u32(sampler.mip_filter),u32(mag)};
    }
    std::string program_key;String(program_key,recipe.vertex_shader);U32(program_key,u32(pass.skin));U32(program_key,pass.static_sun);
    String(program_key,recipe.pixel_shader);String(program_key,LayoutKey(source));String(program_key,nm::StateKey(s));
    U32(program_key,u32(d.screen));String(program_key,recipe.screen_matrix);
    if (recipe.pixel_shader == "water") U32(program_key, u32(d.water_profile));
    for(const auto& p:d.samplers){U32(program_key,p.address_u);U32(program_key,p.address_v);U32(program_key,p.address_w);U32(program_key,p.min_filter);U32(program_key,p.mip_filter);U32(program_key,p.mag_filter);}
    auto program=impl_->programs.find(program_key);
    if(program==impl_->programs.end()) {
        NativeWorldProgramDX11* created=nullptr;
        if(FAILED(impl_->gpu.CreateProgram(d,buffer,created))){
            error=std::string(impl_->gpu.LastDiagnostic())+" [VS="+d.vertex_shader+", PS="+d.pixel_shader+"]";return false;}
        program=impl_->programs.emplace(program_key,created).first;
    }
    const u32 mask=impl_->gpu.ActiveTextureMask(*program->second);
    std::string surface_key=program_key;
    U32(surface_key,u32(pass.owner_identity));U32(surface_key,u32(pass.owner_identity>>32));
    for(unsigned slot=0;slot<16;++slot)if(mask&(1u<<slot)) {
        if(pass.sampler_states[slot].projective){error="active projective sampler needs its source vertex shader interface";return false;}
        const auto texture=std::uint64_t(reinterpret_cast<std::uintptr_t>(pass.textures[slot]));
        U32(surface_key,slot);U32(surface_key,u32(texture));U32(surface_key,u32(texture>>32));
    }
    const auto found=impl_->surfaces.find(surface_key);if(found!=impl_->surfaces.end()){out=&found->second;return true;}
    NativeWorldSurfaceDX11 surface;surface.program=program->second;surface.owner_identity=pass.owner_identity;
    for(unsigned slot=0;slot<16;++slot)if(mask&(1u<<slot))surface.textures[slot]=pass.textures[slot];
    out=&impl_->surfaces.emplace(surface_key,surface).first->second;return true;
}
NativeWorldProgramDX11* NativeWorldResourcesDX11::Program(const NativeWorldSurfaceDX11& s)const{return s.program;}
NativeWorldTexturesDX11 NativeWorldResourcesDX11::Textures(const NativeWorldSurfaceDX11& s,std::uint32_t time)const
{NativeWorldTexturesDX11 result={};std::copy(s.textures,s.textures+16,result.slots);result.continual_time=time;return result;}
