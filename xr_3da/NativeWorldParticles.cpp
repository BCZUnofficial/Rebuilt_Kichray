#include "stdafx.h"
#ifdef KR_STATIC_GAME
#include "NativeRenderStatic.h"
#endif
#include "NativeWorldParticles.h"
#include "NativeWorldScene.h"
#include "NativeParticleLibrary.h"
#include "NativeWorldParticleDrawDX11.h"
#include "NativeWorldEffectMaterials.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"
#include "fmesh.h"
#include <set>

struct NativeWorldParticles::Impl final:INativeParticleServices
{
    NativeWorldScene& scene;NativeWorldParticleDrawDX11 gpu;NativePS::Library library;
    native_model::VertexBuffer layout;
    std::set<IRender_Visual*> visuals,geometries;
    bool created=false;
    Statistics statistics;
    explicit Impl(NativeWorldScene& s):scene(s),gpu(s.DrawContext().GPU(),s.DrawContext().VertexStream()),library(*this)
    {
        const auto vertex=NativeWorldParticleLayoutDX11();layout.stride=vertex.stride;
        for(u32 i=0;i<vertex.element_count;++i){const auto& e=vertex.elements[i];
            layout.declaration.push_back({0,e.offset,native_model::VertexType(e.type),0,native_model::Semantic(e.semantic),e.semantic_index});}
    }
    ~Impl(){R_ASSERT(visuals.empty()&&geometries.empty());if(created)library.OnDestroy();gpu.Destroy();}
    void Check(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),gpu.LastDiagnostic());}
    void Prepare(const EffectShaderRef& shader)
    {
        if(!shader.get())return;
        const auto& source=NativeWorldEffectSource(shader);std::string error;
        const bool valid=scene.Materials().Prepare(source,error);R_ASSERT2(valid,error.c_str());
        // Source shader.create builds all elements before they are submitted.
        // Use the scene's canonical ranks for particles and world geometry alike.
        for(u32 i=0;i<6;++i)if(const auto* element=scene.Materials().Lookup(source,i)){
            const auto* record=scene.Materials().ElementRecordById(element->id);R_ASSERT(record);
            for(const auto* pass:record->passes){const HRESULT hr=scene.DrawContext().PrepareExternalSources(layout,*gpu.BorrowedVertices(),*pass,error);
                R_ASSERT2(SUCCEEDED(hr),error.c_str());}
        }
    }
    IEffectShader* CreateMaterial(const char* shader,const char* textures)override
    {
        auto* material=scene.Effects().Create(shader,textures,false);
        material->AddRef();EffectShaderRef reference(material);Prepare(reference);return material;
    }
    NativePS::CParticleEffect* CreateEffect(const char* name)override
    {
        auto* definition=library.FindPED(name);R_ASSERT3(definition,"Particle effect doesn't exist",name);
        auto* effect=new NativePS::CParticleEffect(*this);effect->Type=MT_PARTICLE_EFFECT;
        visuals.insert(effect);effect->Compile(definition);return effect;
    }
    IRender_Visual* CreateVisual(const char* name)
    {
        if(library.FindPED(name))return CreateEffect(name);
        auto* definition=library.FindPGD(name);R_ASSERT3(definition,"Particle effect or group doesn't exist",name);
        auto* group=new NativePS::CParticleGroup(*this);group->Type=MT_PARTICLE_GROUP;
        visuals.insert(group);group->Compile(definition);return group;
    }
    void DeleteVisual(IRender_Visual*& visual)override{scene.Level().Models().Delete(visual,FALSE);}
    void DestroyedVisual(IRender_Visual* visual)override
    {geometries.erase(visual);visuals.erase(visual);scene.ForgetVisual(visual);}
    void OnDeviceCreate(NativePS::CParticleEffect& effect)override
    {R_ASSERT(gpu.BorrowedVertices());Prepare(effect.GetDefinition()->m_CachedShader);geometries.insert(&effect);}
    void OnDeviceDestroy(NativePS::CParticleEffect& effect)override
    {geometries.erase(&effect);} // Source destroy of an empty geom is permitted.
    FVF::LIT* Lock(NativePS::CParticleEffect& effect,u32 maximum,u32& offset)override
    {R_ASSERT(geometries.count(&effect));void* mapped=nullptr;Check(gpu.Lock(maximum,offset,mapped));return static_cast<FVF::LIT*>(mapped);}
    void Unlock(NativePS::CParticleEffect&,u32 count)override{Check(gpu.Unlock(count));}
    void WorldIdentity()override{scene.WorldIdentity();}
    void Draw(NativePS::CParticleEffect&,u32 offset,u32 vertices,u32 triangles,u32 cull)override
    {
        R_ASSERT(scene.DrawContext().Active()&&triangles==vertices/2);
        const auto compiles=scene.DrawContext().GPU().ReadSubmissionStats().shader_compiles;
        NativeWorldDrawDX11 packet={};std::string error;
        const HRESULT hr=scene.DrawContext().PrepareExternal(layout,*gpu.BorrowedVertices(),scene.CurrentPass(),packet,error);
        R_ASSERT2(SUCCEEDED(hr),error.c_str());Check(gpu.Draw(packet,offset,vertices,cull));
        ++statistics.draws;statistics.vertices+=vertices;
        if(scene.ShadowPhase())++statistics.shadow_draws;
        if(scene.CurrentPass().recipe->distortion)++statistics.distortion_draws;
        R_ASSERT2(scene.DrawContext().GPU().ReadSubmissionStats().shader_compiles==compiles,"Particle shader compilation escaped definition loading");
        auto& statistics=NativeStatisticsDX11();++statistics.calls;statistics.verts+=vertices;statistics.polys+=triangles;
    }
};
NativeWorldParticles::NativeWorldParticles(NativeWorldScene& scene):impl_(new Impl(scene)){}
NativeWorldParticles::~NativeWorldParticles(){delete impl_;}
void NativeWorldParticles::Create(){R_ASSERT(!impl_->created);impl_->Check(impl_->gpu.Create());impl_->library.OnCreate();impl_->created=true;}
void NativeWorldParticles::ResetBegin(){impl_->gpu.ResetBegin();}
void NativeWorldParticles::ResetEnd(){impl_->Check(impl_->gpu.ResetEnd());}
void NativeWorldParticles::PrepareMaterials()
{for(auto it=impl_->library.FirstPED();it!=impl_->library.LastPED();++it)impl_->Prepare((*it)->m_CachedShader);}
IRender_Visual* NativeWorldParticles::CreateVisual(const char* name){return impl_->CreateVisual(name);}
const native_scene::Element* NativeWorldParticles::Lookup(IRender_Visual& visual,u32 slot)
{
    auto* effect=dynamic_cast<NativePS::CParticleEffect*>(&visual);R_ASSERT(effect);
    if(!effect->Material().get())return nullptr;
    return impl_->scene.Materials().Lookup(NativeWorldEffectSource(effect->Material()),slot);
}
NativePS::Library& NativeWorldParticles::Library(){return impl_->library;}
const NativeWorldParticles::Statistics& NativeWorldParticles::Stats()const{return impl_->statistics;}

// Optional visuals supplied by particles.xr must be safe for auto-removal.
extern "C" int __cdecl xrRender_IsOneShotParticleEffect(const char* name)
{
    if(!name || !*name) return 0;
    auto* definition=NativeGeometryScene().Particles().Library().FindPED(name);
    return definition && definition->m_Flags.is(NativePS::CPEDef::dfTimeLimit) && definition->m_fTimeLimit>0.f;
}
