#include "stdafx.h"
#include "NativeWorldDrawContextDX11.h"
#include "NativeViewTorchBeam.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "Environment.h"
#include "NativeWaterImpactSprites.h"
#include "NativeRenderStartup.h"
#include "NativeRainSurface.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
#include "RenderBackendStatistics.h"
#include "xrRender/xrRender_console.h"
#include "SkeletonX.h"
#include "fmesh.h"
#include <map>
#include <set>

namespace
{
NativeWaterSurfaceLightSourceDX11::Key WaterLightKey()
{
    return {Device.dwFrame,g_pGameLevel ? g_pGameLevel->CurrentViewEntity() : nullptr,Device.fTimeGlobal};
}
void ReadWaterLight(NativeWaterSurfaceLightDX11& light)
{
    const CEnvDescriptorMixer& env=g_pGamePersistent->Environment().CurrentEnv;
    CopyMemory(light.sky_color,&env.sky_color,3*sizeof(float));
    light.sky_rotation[0]=_cos(env.sky_rotation);
    light.sky_rotation[1]=_sin(env.sky_rotation);
    NativeViewTorchBeam(light.torch_position_range,light.torch_direction_cos,light.torch_color);
}
}

struct NativeWorldDrawContextDX11::PreparedCache
{
    struct Entry {const native_model::Mesh* source;const NativeWorldMaterialSet::PassRecord* pass;
        NativeWorldMeshBindingDX11 mesh;const NativeWorldSurfaceDX11* surface;bool software;u32 rain_surface_flags;};
    std::map<IRender_Visual*,std::vector<Entry>> visuals;
    // Immutable material/hierarchy classification survives device reset.
    std::set<IRender_Visual*> foliage;
    Entry* Find(IRender_Visual& v,const native_model::Mesh& mesh,const NativeWorldMaterialSet::PassRecord& pass)
    {auto i=visuals.find(&v);if(i==visuals.end())return nullptr;
     for(auto& e:i->second)if(e.source==&mesh&&e.pass==&pass)return &e;return nullptr;}
    void RebindSoftware(NativeWorldVertexBufferDX11* buffer)
    {for(auto& visual:visuals)for(auto& entry:visual.second)if(entry.software)entry.mesh.vertices=buffer;}
};

NativeWorldDrawContextDX11::NativeWorldDrawContextDX11(NativeDeviceDX11& device,NativeRenderResourcesDX11& core)
    :gpu_(device,core),resources_(gpu_,core),stream_(gpu_),software_(stream_),
     impact_sprites_(new NativeWaterImpactSprites(device,core)),prepared_(new PreparedCache)
{
    world_.identity();view_.identity();projection_.identity();std::string error;
    gpu_.SetWaterSurfaceLightSource({WaterLightKey,ReadWaterLight,water_weather_.weather,
                                    water_weather_.phase,&water_weather_.rain_epoch,&water_steps_});
    const bool valid=native_model::DecodeFVF(D3DFVF_XYZ|D3DFVF_NORMAL|D3DFVF_TEX1,software_layout_.declaration,software_layout_.stride,error);
    R_ASSERT2(valid,error.c_str());
}
NativeWorldDrawContextDX11::~NativeWorldDrawContextDX11()
{R_ASSERT(!active_);delete impact_sprites_;delete prepared_;resources_.Clear();software_.Destroy();stream_.Destroy();}
void NativeWorldDrawContextDX11::Check(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),gpu_.LastDiagnostic());}
void NativeWorldDrawContextDX11::Create(u32 bytes,NativeWorldAlbedoDX11 profile,bool hardware_shadow)
{profile_=profile;resources_.SetHardwareShadow(hardware_shadow);Check(gpu_.Resize(Device.dwWidth,Device.dwHeight,profile_));Check(stream_.Create(bytes));Check(software_.Create());impact_sprites_->Prepare();}
void NativeWorldDrawContextDX11::ResetBegin()
{R_ASSERT(!active_);water_steps_.Clear();impact_sprites_->Clear();prepared_->RebindSoftware(nullptr);software_.ResetBegin();stream_.ResetBegin();gpu_.ReleaseTargets();constant_owner_=0;constant_table_=0;matrix_dirty_=true;}
void NativeWorldDrawContextDX11::ResetEnd(u32 bytes)
{
    Check(gpu_.Resize(Device.dwWidth,Device.dwHeight,profile_));Check(stream_.Create(bytes));Check(software_.ResetEnd());
    // Source ResourceManager::reset_end remarks geometries using the old shared
    // VB. Static buffers, material programs and prepared draw records survive.
    prepared_->RebindSoftware(software_.BorrowedBuffer());
    impact_sprites_->Prepare();
}
void NativeWorldDrawContextDX11::FrameBegin()
{
    R_ASSERT(!active_);ObjectWetness(0);Check(stream_.Flush());
    if(water_weather_frame_==Device.dwFrame || !g_pGameLevel || !g_pGamePersistent ||
       Device.Paused() || Device.dwPrecacheFrame)return;
    auto& env=g_pGamePersistent->Environment();
    if(!env.Current[0] || !env.Current[1])return;
    water_weather_frame_=Device.dwFrame;
    if(!water_weather_.ready)water_weather_.SeedClock(EnvironmentTimeOfDay(env));
    const auto& current=env.CurrentEnv;
    water_weather_.Update(current.rain_density,current.wind_direction,current.wind_velocity,Device.fTimeDelta);
}
void NativeWorldDrawContextDX11::PrepareScene(){R_ASSERT(!active_);Check(gpu_.PrepareScene(NativeWetSurfacesEnabled()!=FALSE));}
void NativeWorldDrawContextDX11::Begin()
{
    R_ASSERT(!active_);view_.set(NativeViewMatrixDX11());projection_.set(NativeProjectionMatrixDX11());
    constant_owner_=0;constant_table_=0;matrix_dirty_=true;
    Check(gpu_.BeginScene(ps_r__tf_Anisotropic,ps_r2_tf_Mipbias));active_=true;shadow_=false;
}
void NativeWorldDrawContextDX11::End(){R_ASSERT(active_&&!shadow_&&!surface_);Check(gpu_.EndScene());active_=false;}
void NativeWorldDrawContextDX11::SuspendGeometry(){R_ASSERT(active_&&!shadow_&&!surface_);Check(gpu_.SuspendScene());active_=false;}
void NativeWorldDrawContextDX11::BeginShadow(const NativeWorldGeometryDX11::ShadowPass& pass,const Fmatrix& view,const Fmatrix& projection)
{
    R_ASSERT(!active_);view_.set(view);projection_.set(projection);world_.identity();
    constant_owner_=0;constant_table_=0;matrix_dirty_=true;
    // Source phase_scene_end disables anisotropy before the light/shadow passes.
    Check(gpu_.BeginShadowPass(pass,1,ps_r2_tf_Mipbias));shadow_target_=pass;active_=shadow_=true;
}
void NativeWorldDrawContextDX11::EndShadow()
{R_ASSERT(active_&&shadow_);Check(gpu_.EndShadowPass());shadow_target_={};active_=shadow_=false;}
void NativeWorldDrawContextDX11::BeginSurface(const NativeWorldGeometryDX11::SurfacePass& pass,const Fmatrix& view,const Fmatrix& projection)
{
    R_ASSERT(!active_);view_.set(view);projection_.set(projection);constant_owner_=0;constant_table_=0;matrix_dirty_=true;
    // R2 phase_scene_end disables anisotropy before emissive/forward/distortion.
    Check(gpu_.BeginSurfacePass(pass,1,ps_r2_tf_Mipbias));active_=surface_=true;shadow_=false;
}
void NativeWorldDrawContextDX11::EndSurface()
{R_ASSERT(active_&&surface_);Check(gpu_.EndSurfacePass());active_=surface_=false;}
void NativeWorldDrawContextDX11::World(const Fmatrix& m){world_.set(m);matrix_dirty_=true;}
void NativeWorldDrawContextDX11::View(const Fmatrix& m){view_.set(m);matrix_dirty_=true;}
void NativeWorldDrawContextDX11::Projection(const Fmatrix& m){projection_.set(m);matrix_dirty_=true;}
void NativeWorldDrawContextDX11::DepthRange(float minimum,float maximum){Check(gpu_.SetDepthRange(minimum,maximum));}
void NativeWorldDrawContextDX11::LightMaterial(const NativeWorldMaterialSet::PassRecord& p,float hemi,float sun)
{if(p.has_base_sampler)globals_.Material(constants_,hemi,sun,p.base_texture_material);}
void NativeWorldDrawContextDX11::ObjectWetness(float encoded)
{constants_.native_wetness[0]=(encoded>=1.f&&encoded<=2.f)?encoded:0.f;}
void NativeWorldDrawContextDX11::CopyMaterial(float (&out)[4])const
{std::copy(constants_.material,constants_.material+4,out);}
void NativeWorldDrawContextDX11::ClearLevelResources()
{
    R_ASSERT(!active_);prepared_->visuals.clear();prepared_->foliage.clear();gpu_.InvalidateBindings();resources_.Clear();
    water_weather_={};water_weather_frame_=u32(-1);
    water_steps_.Clear();
    impact_sprites_->Clear();
}
void NativeWorldDrawContextDX11::AddWaterStep(const Fvector& surface,float strength,float birthTime)
{
    // Distant contacts are already subpixel and must not evict nearby feet.
    if(Device.vCameraPosition.distance_to_sqr(surface)>48.f*48.f) return;
    water_steps_.Add(surface.x,surface.y,surface.z,strength,birthTime);
    gpu_.InvalidateWaterSurfaceLight();
}
void NativeWorldDrawContextDX11::AddWaterImpact(const Fvector& position,native_water::StepRipples::Source source,float birthTime)
{
    if(position.distance_to_sqr(Device.vCameraPosition)>100.f*100.f)return;
    water_steps_.Add(position.x,position.y,position.z,1.f,birthTime,source);
    gpu_.InvalidateWaterSurfaceLight();
}
void NativeWorldDrawContextDX11::AddWaterBubbles(const Fvector& start,const Fvector& end,float birthTime)
{
    impact_sprites_->Trail(start,end,birthTime);
}
void NativeWorldDrawContextDX11::DrawWaterBubbles()
{
    if(impact_sprites_->DrawBubbles(Device.fTimeGlobal))gpu_.InvalidateBindings();
}
void NativeWorldDrawContextDX11::ForgetVisual(IRender_Visual* v){prepared_->visuals.erase(v);prepared_->foliage.erase(v);}
void NativeWorldDrawContextDX11::PrepareRainHierarchy(IRender_Visual& visual,IRender_Visual* const* children,std::size_t count)
{
    // Children are already prepared, so no material lookup/recursion enters submit.
    bool foliage=false;for(std::size_t i=0;i<count;++i)foliage=foliage||RainFoliage(children[i]);
    if(foliage)prepared_->foliage.insert(&visual);else prepared_->foliage.erase(&visual);
}
bool NativeWorldDrawContextDX11::RainFoliage(IRender_Visual* visual)const
{return prepared_->foliage.find(visual)!=prepared_->foliage.end();}
void NativeWorldDrawContextDX11::ForgetMaterialOwner(std::uint64_t owner)
{resources_.ForgetMaterialOwner(owner);if(constant_owner_==owner){constant_owner_=0;constant_table_=0;}}
void NativeWorldDrawContextDX11::CollectUnusedMeshes(){R_ASSERT(!active_);resources_.CollectUnusedMeshes();}
void NativeWorldDrawContextDX11::Prepare(IRender_Visual& visual,const native_model::VisualData& data,
    const native_model::Mesh& source,const NativeWorldMaterialSet::PassRecord& pass)
{
    if(prepared_->Find(visual,source,pass))return;
    PreparedCache::Entry entry={&source,&pass,{},nullptr,false,0};std::string error;
    R_ASSERT(pass.recipe&&pass.pass<pass.recipe->passes.size());
    const auto& recipe=pass.recipe->passes[pass.pass];
    const char* base_texture=nullptr;
    for(const auto& sampler:recipe.samplers)if(sampler.name=="s_base"){base_texture=sampler.texture.c_str();break;}
    entry.rain_surface_flags=native_rain_surface::Flags(recipe.vertex_shader.c_str(),recipe.pixel_shader.c_str(),pass.state.alpha_test,base_texture,data);
    if(entry.rain_surface_flags&native_rain_surface::FoliageBit)prepared_->foliage.insert(&visual);
    const native_model::VertexBuffer* layout=nullptr;
    if(data.skin.format&&data.skin.mode==native_model::SkinMode::Software) {
        entry.software=true;entry.mesh.vertices=software_.BorrowedBuffer();layout=&software_layout_;
        const bool valid=resources_.Indices(source.indices,entry.mesh.indices,error);R_ASSERT2(valid,error.c_str());
    } else {
        const bool valid=resources_.Mesh(source,entry.mesh,error);R_ASSERT2(valid,error.c_str());layout=source.vertices.get();
    }
    R_ASSERT(pass.recipe&&layout&&entry.mesh.vertices);
    const bool ready=resources_.Surface(pass,*layout,*entry.mesh.vertices,entry.surface,error);
    R_ASSERT2(ready,error.c_str());prepared_->visuals[&visual].push_back(entry);
}
void NativeWorldDrawContextDX11::ApplyConstants(const NativeWorldMaterialSet::PassRecord& pass)
{
    if(constant_table_!=pass.groups.constants||constant_owner_!=pass.owner_identity) {
        constant_owner_=pass.owner_identity;constant_table_=pass.groups.constants;globals_.Apply(constants_);
        if(pass.detail_used&&!pass.recipe->detail_identity.empty())globals_.Detail(constants_,pass.recipe->detail_scale);
    }
}
void NativeWorldDrawContextDX11::UpdateMatrices()
{if(matrix_dirty_){NativeModelMatrices(world_,view_,projection_,constants_);matrix_dirty_=false;}}
HRESULT NativeWorldDrawContextDX11::PrepareExternalSources(const native_model::VertexBuffer& layout,
    NativeWorldVertexBufferDX11& vertices,const NativeWorldMaterialSet::PassRecord& pass,std::string& error)
{
    const NativeWorldSurfaceDX11* surface=nullptr;
    return resources_.Surface(pass,layout,vertices,surface,error)?S_OK:E_FAIL;
}
HRESULT NativeWorldDrawContextDX11::PrepareExternal(const native_model::VertexBuffer& layout,
    NativeWorldVertexBufferDX11& vertices,const NativeWorldMaterialSet::PassRecord& pass,
    NativeWorldDrawDX11& draw,std::string& error)
{
    error.clear();if(!active_||!pass.recipe){error="external geometry requires an active phase and canonical material pass";return E_UNEXPECTED;}
    const NativeWorldSurfaceDX11* surface=nullptr;
    if(!resources_.Surface(pass,layout,vertices,surface,error))return E_FAIL;
    ApplyConstants(pass);UpdateMatrices();
    draw.vertices=&vertices;draw.program=resources_.Program(*surface);draw.constants=&constants_;
    draw.rain_surface_flags=0; // External batches have no single immutable source visual.
    draw.skinned=false;draw.bone_rows=nullptr;draw.bone_row_count=0;draw.textures=resources_.Textures(*surface,Device.dwTimeContinual);
    return S_OK;
}
void NativeWorldDrawContextDX11::Draw(IRender_Visual& visual,const native_model::VisualData& data,
    const NativeModelDrawRange& range,CKinematics* skeleton,const NativeWorldMaterialSet::PassRecord& pass)
{
    R_ASSERT(active_&&range.mesh&&pass.recipe);ApplyConstants(pass);
    const bool skinned=data.skin.format!=0;
    if(skinned){
        R_ASSERT(skeleton);
        if(data.skin.mode==native_model::SkinMode::Single){
            Fmatrix effective_world;NativeModelSkinWorld(data.skin,*skeleton,world_,effective_world);
            // Source RM_SINGLE publishes RCache.m_w and leaves it changed.
            // Only the next explicit World callback restores submitted state.
            world_.set(effective_world);matrix_dirty_=true;
        }
    }
    UpdateMatrices();
    if(data.type==MT_TREE_ST||data.type==MT_TREE_PM) {
        NativeTreeFrameInput input={Device.dwFrame,Device.fTimeGlobal,ps_r__Tree_w_rot,ps_r__Tree_w_amp,
            ps_r__Tree_w_speed,ps_r__Tree_SBC,ps_r__Tree_Wave};trees_.Apply(input,data.tree,view_,constants_);
    }
    PreparedCache::Entry* entry=prepared_->Find(visual,*range.mesh,pass);
    if(!entry){Prepare(visual,data,*range.mesh,pass);entry=prepared_->Find(visual,*range.mesh,pass);}
    R_ASSERT(entry);NativeWorldMeshBindingDX11 mesh=entry->mesh;
    u32 vertex_offset=range.first_vertex;
    if(skinned&&data.skin.mode==native_model::SkinMode::Software) {
        NativeVisualOwner* owner=NativeVisualData(&visual);R_ASSERT(owner);
        vertex_offset=NativeModelSoftwareSkin(data.skin,*skeleton,range.vertex_count,owner->SoftwareSkinCache(),software_);
        mesh.vertices=software_.BorrowedBuffer();
    }
    const NativeWorldSurfaceDX11* surface=entry->surface;
    float bones[234*4];u32 rows=skinned?NativeModelBoneRows(data.skin,*skeleton,bones,234):0;
    NativeWorldDrawDX11 draw={mesh.vertices,mesh.indices,resources_.Program(*surface),s32(vertex_offset),
        range.first_index,range.index_count,&constants_,rows?bones:nullptr,rows,resources_.Textures(*surface,Device.dwTimeContinual)};
    draw.skinned=skinned;draw.rain_surface_flags=entry->rain_surface_flags;
    Check(gpu_.Draw(draw));
    auto& statistics=NativeStatisticsDX11();statistics.calls++;statistics.polys+=range.index_count/3;statistics.verts+=range.vertex_count;
    if(skinned) {
        statistics.r.s_dynamic.add(range.vertex_count);
        switch(data.skin.mode){
        case native_model::SkinMode::Software:statistics.r.s_dynamic_sw.add(range.vertex_count);break;
        case native_model::SkinMode::Single:statistics.r.s_dynamic_inst.add(range.vertex_count);break;
        case native_model::SkinMode::OneBone:statistics.r.s_dynamic_1B.add(range.vertex_count);break;
        case native_model::SkinMode::TwoBones:statistics.r.s_dynamic_2B.add(range.vertex_count);break;
        }
    } else if(data.type==MT_TREE_ST||data.type==MT_TREE_PM)statistics.r.s_flora.add(range.vertex_count);
    else statistics.r.s_static.add(range.vertex_count);
}
