#include "stdafx.h"
#include "FrameTaskBarrier.h"
#include "NativeWorldParticles.h"
#include "NativeParticleEffect.h"
#include "NativeParticleGroup.h"
#include "NativeWorldEffects.h"
#include "NativeWorldPostProcessPass.h"
#include "NativeWorldLightingConsumers.h"
#include "NativeWorldFrame.h"
#include "NativeWorldEffectMaterials.h"
#include "NativeWorldWallmarksPass.h"
#include "NativeDeviceDX11.h"
#include "NativeWorldScene.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeRenderStartup.h"
#include "NativeWorldLightPasses.h"
#include "NativeWorldCombinePass.h"
#include "NativeWorldSurfacePasses.h"
#include "NativeWorldDetailsPass.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
#include "IGame_Persistent.h"
#include "SkeletonCustom.h"
#include "FHierrarhyVisual.h"
#include "xrRender/xrRender_console.h"
#include "fmesh.h"
#include "x_ray.h"
#include "xr_object.h"

extern ENGINE_API BOOL r2_sun_static;
extern ENGINE_API u32 GetSunShadowMapSize();
extern ENGINE_API int rsDVB_Size;
extern float ps_r2_lt_smooth;

NativeWorldScene::NativeWorldScene(IRender_interface& facade,NativeDeviceDX11& device,NativeRenderResourcesDX11& core)
    :facade_(facade),device_(device),core_(core),lights_(light_settings_),lighting_(lights_),draw_(device,core),lod_(draw_.GPU(),draw_.VertexStream())
{
    const auto layout=NativeWorldLodLayoutDX11();lod_layout_.stride=layout.stride;
    for(u32 i=0;i<layout.element_count;++i){const auto& e=layout.elements[i];
        lod_layout_.declaration.push_back({0,e.offset,native_model::VertexType(e.type),0,native_model::Semantic(e.semantic),e.semantic_index});}
    level_=new NativeWorldLevel(*this,visibility_,*this);
    host_.reset(new NativeSceneEngineHost(facade_,level_->Portals(),level_->HOM(),*this,lighting_));
    lights_.SetThresholds(host_->Thresholds());
}
NativeWorldScene::~NativeWorldScene()
{
    if(created_)Device.seqFrame.Remove(this);
    Unload();
    delete frame_;frame_=nullptr;
    delete frame_lighting_;frame_lighting_=nullptr;
    delete frame_effects_;frame_effects_=nullptr;
    delete postprocess_;postprocess_=nullptr;
    delete surface_passes_;surface_passes_=nullptr;
    delete combine_pass_;combine_pass_=nullptr;
    delete light_passes_;light_passes_=nullptr;
    // The model pool's destructor can still report visual destruction. Keep
    // its graph/material/GPU callback recipients alive until that has finished.
    delete level_;level_=nullptr;
    delete particles_;particles_=nullptr;host_.reset();
    delete effects_;effects_=nullptr;delete sprites_;sprites_=nullptr;
    materials_.reset();library_.Unload();
}
void NativeWorldScene::Create()
{
    R_ASSERT(!created_);std::string error;const bool loaded=library_.Load(error);R_ASSERT2(loaded,error.c_str());
    options_.hardware_shadow=strstr(Core.Params,"-r4xx")==nullptr;
    materials_.reset(new NativeWorldMaterialSet(library_,core_,options_,r2_sun_static!=FALSE));
    draw_.Create(rsDVB_Size*1024,options_.hardware_shadow?NativeWorldAlbedoDX11::MixedRGBA8:NativeWorldAlbedoDX11::TransferRGBA8,options_.hardware_shadow);
    const HRESULT hr=lod_.Create();R_ASSERT2(SUCCEEDED(hr),lod_.LastDiagnostic());
    sprites_=new NativeWorldSpritesDX11(draw_,*this);sprites_->Create();
    effects_=new NativeWorldEffectMaterials(*this,library_,core_,options_,r2_sun_static!=FALSE);
    // Selected SoC NV/D24X8 profile, independent of DX11 feature/quality caps.
    // Source target jitter consumes Random before particle definitions load.
    NativeWorldLightingProfileDX11 profile;profile.static_sun=r2_sun_static!=FALSE;
    profile.hardware_shadow=profile.hardware_pcf=profile.fp16_blend=options_.hardware_shadow;
    if (strstr(Core.Params, "-r4_sun_far_pcf1"))
        profile.sun_far_filter = NativeWorldLightingProfileDX11::SunFarFilter::Single;
    else if (strstr(Core.Params, "-r4_sun_far_pcf4"))
        profile.sun_far_filter = NativeWorldLightingProfileDX11::SunFarFilter::Wide;
    profile.shadow_jitter=strstr(Core.Params,"-sjitter")!=nullptr;
    profile.sun_filter=strstr(Core.Params,"-sunfilter")!=nullptr;
    int softShadows = 0, minSoftShadows = 0, maxSoftShadows = 1;
    Console->GetInteger("r4_soft_shadows_active", softShadows, minSoftShadows, maxSoftShadows);
    profile.near_sun_pcss = softShadows != 0 && profile.hardware_pcf && !profile.static_sun && !profile.sun_filter;
    profile.sun_temporal = profile.hardware_pcf && profile.fp16_blend && !profile.static_sun && !profile.sun_filter
        && strstr(Core.Params, "-r4_sun_no_temporal") == nullptr;
    Msg("* R4 soft sun shadows: %s", profile.near_sun_pcss ? "on" : "off");
    profile.translucent_shadows=strstr(Core.Params,"-tsh")!=nullptr;
    translucent_shadows_=profile.translucent_shadows;
    profile.nv_stencil=strstr(Core.Params,"-nonvs")==nullptr;
    for(u32 size:{1536u,2048u,2560u,3072u,4096u}){char option[32];sprintf_s(option,"-smap%u",size);if(strstr(Core.Params,option))profile.shadow_size=size;}
    profile.sun_shadow_size=profile.static_sun?profile.shadow_size:GetSunShadowMapSize();
    Msg("* Shadow maps: local=%u sun=%u",profile.shadow_size,profile.sun_shadow_size);
    light_passes_=new NativeWorldLightPasses(*this,device_,core_);light_passes_->Create(profile,true,true);
    NativeWorldCombineDX11::Options combine;combine.static_sun=profile.static_sun;
    combine.fp16_filter=options_.hardware_shadow;combine.motion_blur=strstr(Core.Params,"-mblur")!=nullptr;
    if(const char* gloss=strstr(Core.Params,"-gloss ")){combine.force_gloss=true;combine.force_gloss_value=float(atoi(gloss+xr_strlen("-gloss ")))/255.f;}
    CreateCombinePass(combine);CreateSurfacePasses();
    postprocess_=new NativeWorldPostProcessPass(*this,device_,core_);postprocess_->Create();
    frame_effects_=new NativeWorldEffects(*this,device_);
    frame_lighting_=new NativeWorldLightingConsumers(*this);
    frame_=new NativeWorldFrame(*this,*frame_lighting_,*frame_effects_);
    particles_=new NativeWorldParticles(*this);particles_->Create();light_passes_->CreateQueries();
    ConfigureDetails({24,3});
    UpdateSettings();Device.seqFrame.Add(this,REG_PRIORITY_HIGH+0x12345678);created_=true;
}
void NativeWorldScene::UpdateSettings()
{
    light_settings_.no_shadows=strstr(Core.Params,"-noshadows")!=nullptr;
    light_settings_.allow_static_lights=ps_r2_ls_flags.test(R2FLAG_R1LIGHTS)!=FALSE;
    light_settings_.gi_enabled=ps_r2_ls_flags.test(R2FLAG_GI)!=FALSE;
    light_settings_.light_sleep_frames=ps_r__LightSleepFrames;
    light_settings_.hemi_samples=ps_r2_dhemi_count;
    light_settings_.gi_photons=ps_r2_GI_photons;
    light_settings_.slight_fade=ps_r2_slight_fade;
    light_settings_.sun_lumscale=ps_r2_sun_lumscale;
    light_settings_.hemi_scale=ps_r2_dhemi_scale;
    light_settings_.smooth_factor=ps_r2_lt_smooth;
    light_settings_.gi_clip=ps_r2_GI_clip;
    light_settings_.gi_reflectance=ps_r2_GI_refl;
}
void NativeWorldScene::Load(IReader& reader,const CDB::MODEL* collision,const CDB::TRI* triangles)
{
    R_ASSERT(created_&&!Ready());UpdateSettings();
    level_->LoadGeometry(reader,collision,triangles,false);
    host_->BuildLevelTree(level_->Visuals());
    for(auto* visual:level_->Visuals())PrepareVisual(*visual);
    if (light_passes_) light_passes_->LoadLevelWater();
    effects_->PrepareAll();
    if(combine_pass_) combine_pass_->PrepareLevelWater();
}
void NativeWorldScene::Unload()
{
    if(!level_)return;
    WaitForFrameTasks();
    core_.CancelTextureBatch();
    core_.SetDeferredTextureLoading(false);
    if(details_)details_->StopParallel();
    Device.remove_from_seq_parallel(fastdelegate::FastDelegate0<>(this,&NativeWorldScene::CalculateHOM));
    if(combine_pass_)combine_pass_->BeforeLevelUnload();
    if(light_passes_)light_passes_->BeforeLevelUnload();
    host_->ClearGraphs();draw_.ClearLevelResources();
    level_->UnloadGeometry();bound_={};
}
void NativeWorldScene::FinishTextureLoad()
{
    core_.SetDeferredTextureLoading(false);
    core_.FinishTextureBatch();
    core_.UploadDeferredTextures();
}
void NativeWorldScene::ResetBegin()
{
    core_.CancelTextureBatch(true);
    if(details_)details_->StopParallel();
    if(wallmarks_)wallmarks_->ResetBegin();
    if(particles_)particles_->ResetBegin();
    if(sprites_)sprites_->ResetBegin();
    if(postprocess_)postprocess_->ResetBegin();
    if(surface_passes_)surface_passes_->ResetBegin();
    if(combine_pass_)combine_pass_->ResetBegin();
    if(light_passes_)light_passes_->ResetBegin();
    lod_.ResetBegin();
    draw_.ResetBegin();
}
void NativeWorldScene::ResetEnd(){draw_.ResetEnd(rsDVB_Size*1024);const HRESULT hr=lod_.ResetEnd();R_ASSERT2(SUCCEEDED(hr),lod_.LastDiagnostic());if(particles_)particles_->ResetEnd();if(sprites_)sprites_->ResetEnd();if(wallmarks_)wallmarks_->ResetEnd();if(light_passes_)light_passes_->ResetEnd();if(combine_pass_)combine_pass_->ResetEnd();if(surface_passes_)surface_passes_->ResetEnd();if(postprocess_)postprocess_->ResetEnd();}
void NativeWorldScene::Frame()
{
    level_->Models().DeleteQueue();draw_.CollectUnusedMeshes();
}
void NativeWorldScene::OnFrame()
{
    Frame();
    if (Ready() && details_) details_->Manager().draw_distance=NativeGrassDistance();
    if(Ready()&&ps_r2_ls_flags.test(R2FLAG_EXP_MT_CALC))
    {
        // Source inserts Details first and HOM second at the front: the worker
        // therefore updates HOM before Details tests its slot visibility.
        if(details_)details_->Schedule();
        Device.seqParallel.insert(Device.seqParallel.begin(),
            fastdelegate::FastDelegate0<>(this,&NativeWorldScene::CalculateHOM));
    }
}
void __stdcall NativeWorldScene::CalculateHOM(){level_->HOM().MT_RENDER();}
void NativeWorldScene::Calculate()
{
    R_ASSERT(Ready());UpdateSettings();
    const native_scene::CameraSettings settings={Device.dwWidth,Device.dwHeight,Device.fFOV,
        ps_r__LOD,ps_r__ssaDISCARD,ps_r__ssaDONTSORT,ps_r2_ssaLOD_A,ps_r2_ssaLOD_B,
        ps_r__GLOD_ssa_start,ps_r__GLOD_ssa_end,ps_r__ssaHZBvsTEX,ps_r2_df_parallax_range};
    host_->Calculate(settings);
}
void NativeWorldScene::Render(bool menu,bool ready)
{R_ASSERT(created_&&frame_);frame_->Render(menu,ready);}
void NativeWorldScene::PrepareVisibility()
{
    facade_.ViewBase.CreateFromMatrix(Device.mFullTransform,FRUSTUM_P_LRTB+FRUSTUM_P_FAR);facade_.View=nullptr;
    if(!ps_r2_ls_flags.test(R2FLAG_EXP_MT_CALC)){level_->HOM().Enable();level_->HOM().Render(facade_.ViewBase);}
}
void NativeWorldScene::CollectMain(bool capture,xr_vector<Fbox>* receivers)
{
    host_->SetDistortion(false);ConfigurePhase(true,true,false,capture);
    host_->SetRecorder(receivers);host_->Main(Device.mFullTransform,true);
    host_->SetRecorder(nullptr);ConfigurePhase(true,true,false,false);
}
void NativeWorldScene::ConfigurePhase(bool normal,bool p0,bool p1,bool wallmarks)
{shadow_phase_=!normal;host_->ConfigurePhase(normal,p0,p1,wallmarks);}
void NativeWorldScene::BeginGeometry(){draw_.ObjectWetness(0);draw_.Begin();}
void NativeWorldScene::EndGeometry(){draw_.End();}
void NativeWorldScene::BeginGeometryFrame(){draw_.FrameBegin();}
void NativeWorldScene::PrepareGeometry()
{
    if(combine_pass_)combine_pass_->PrepareCameraRain();
    draw_.PrepareScene();
}
void NativeWorldScene::DrawOpaque(){host_->RenderGraph(0);}
void NativeWorldScene::DrawHUD(){host_->RenderHUD();}
void NativeWorldScene::DrawLODs(bool setup,bool clear){draw_.ObjectWetness(0);const HRESULT hr=lod_.Render(*host_,*this,setup,clear);R_ASSERT2(SUCCEEDED(hr),lod_.LastDiagnostic());}
std::uint32_t NativeWorldScene::RainSurfaceFlags(native_scene::VisualId id)
{return draw_.RainFoliage(host_->Visual(id))?16u:0u;}
void NativeWorldScene::PrepareVisual(IRender_Visual& visual)
{
    if(auto* group=dynamic_cast<NativePS::CParticleGroup*>(&visual)){
        for(auto& item:group->items){xr_vector<IRender_Visual*> children;item.GetVisuals(children);for(auto* child:children)PrepareVisual(*child);}return;
    }
    if(dynamic_cast<NativePS::CParticleEffect*>(&visual))return; // All passes were prepared at definition creation.
    NativeVisualOwner* owner=NativeVisualData(&visual);R_ASSERT(owner);const auto& data=owner->Data();
    std::string error;const bool valid=materials_->Prepare(data,error);R_ASSERT2(valid,error.c_str());
    if(data.type==MT_LOD)for(u32 slot:{4u,1u}){
        // A source details_lod script can contain only l_special/E4. Prewarm
        // existing elements; require the selected slot only when it is drawn.
        const auto* element=materials_->Lookup(data,slot);if(!element)continue;
        const auto* record=materials_->ElementRecordById(element->id);R_ASSERT(record&&!record->passes.empty());
        const HRESULT hr=draw_.PrepareExternalSources(lod_layout_,*lod_.BorrowedVertexBuffer(),*record->passes.front(),error);
        R_ASSERT2(SUCCEEDED(hr),error.c_str());
    }
    if(data.has_mesh)for(u32 slot=0;slot<2;++slot){
        const auto* element=materials_->Lookup(data,slot);if(!element)continue;
        // The graph routes these to the forward/strict/wallmark consumers.
        if(element->priority/2!=0||element->strict||element->wallmark)continue;
        const auto* record=materials_->ElementRecordById(element->id);R_ASSERT(record);
        for(const auto* pass:record->passes)draw_.Prepare(visual,data,data.mesh,*pass);
    }
    if(light_passes_)PrepareShadowMesh(visual,data);
    if(surface_passes_)PrepareSurfaceMesh(visual,data);
    if(auto* hierarchy=dynamic_cast<FHierrarhyVisual*>(&visual)){
        for(auto* child:hierarchy->children)PrepareVisual(*child);
        draw_.PrepareRainHierarchy(visual,hierarchy->children.data(),hierarchy->children.size());
    }
    if(CKinematics* skeleton=visual.dcast_PKinematics())if(skeleton->m_lod)PrepareVisual(*skeleton->m_lod);
}
void NativeWorldScene::PrepareShadowMesh(IRender_Visual& visual,const native_model::VisualData& data)
{
    if(data.has_mesh){
        const auto* element=materials_->Lookup(data,2);
        // Source shadow collection applies the priority mask before routing
        // strict nodes; wallmarks remain regular casters because its capture
        // mask is off. Prepare every admitted E2 before its first submission.
        if(element&&(element->priority/2==0||(translucent_shadows_&&element->priority/2==1))){
            const auto* record=materials_->ElementRecordById(element->id);R_ASSERT(record);
            // NativeVisualOwner follows source Fvisual/FProgressive: shadow
            // submission selects the authored fast geometry when present.
            const auto& mesh=!data.skin.format&&data.has_fast_mesh?data.fast_mesh:data.mesh;
            for(const auto* pass:record->passes)draw_.Prepare(visual,data,mesh,*pass);
        }
    }
}
void NativeWorldScene::PrepareShadowVisual(IRender_Visual& visual)
{
    NativeVisualOwner* owner=NativeVisualData(&visual);R_ASSERT(owner);PrepareShadowMesh(visual,owner->Data());
    if(auto* hierarchy=dynamic_cast<FHierrarhyVisual*>(&visual))for(auto* child:hierarchy->children)PrepareShadowVisual(*child);
    if(CKinematics* skeleton=visual.dcast_PKinematics())if(skeleton->m_lod)PrepareShadowVisual(*skeleton->m_lod);
}
NativeWorldLightPasses& NativeWorldScene::CreateLightPasses(const NativeWorldLightingProfileDX11& profile,bool dbt)
{
    R_ASSERT(created_&&!light_passes_);translucent_shadows_=profile.translucent_shadows;
    light_passes_=new NativeWorldLightPasses(*this,device_,core_);light_passes_->Create(profile,dbt);
    if (Ready()) light_passes_->LoadLevelWater();
    for(auto* visual:level_->Visuals())PrepareShadowVisual(*visual);
    return *light_passes_;
}
NativeWorldCombinePass& NativeWorldScene::CreateCombinePass(const NativeWorldCombineDX11::Options& options)
{
    R_ASSERT(light_passes_&&!combine_pass_);combine_pass_=new NativeWorldCombinePass(*this,*light_passes_,device_,core_);
    combine_pass_->Create(options);return *combine_pass_;
}
void NativeWorldScene::PrepareSurfaceMesh(IRender_Visual& visual,const native_model::VisualData& data)
{
    if(!data.has_mesh)return;
    bool special=false;
    for(u32 slot=0;slot<2;++slot){
        const auto* element=materials_->Lookup(data,slot);if(!element)continue;
        special|=element->emissive;
        // Static level wallmarks are consumed in the dedicated albedo phase.
        const auto* record=materials_->ElementRecordById(element->id);R_ASSERT(record);
        for(const auto* pass:record->passes)draw_.Prepare(visual,data,data.mesh,*pass);
    }
    const auto* element=materials_->Lookup(data,4);
    if(element&&(special||element->distort)){
        const auto* record=materials_->ElementRecordById(element->id);R_ASSERT(record);
        for(const auto* pass:record->passes)draw_.Prepare(visual,data,data.mesh,*pass);
    }
}
void NativeWorldScene::PrepareSurfaceVisual(IRender_Visual& visual)
{
    NativeVisualOwner* owner=NativeVisualData(&visual);R_ASSERT(owner);PrepareSurfaceMesh(visual,owner->Data());
    if(auto* hierarchy=dynamic_cast<FHierrarhyVisual*>(&visual))for(auto* child:hierarchy->children)PrepareSurfaceVisual(*child);
    if(CKinematics* skeleton=visual.dcast_PKinematics())if(skeleton->m_lod)PrepareSurfaceVisual(*skeleton->m_lod);
}
NativeWorldSurfacePasses& NativeWorldScene::CreateSurfacePasses()
{
    R_ASSERT(light_passes_&&combine_pass_&&!surface_passes_);
    surface_passes_=new NativeWorldSurfacePasses(*this,*light_passes_,*combine_pass_);surface_passes_->Create();
    for(auto* visual:level_->Visuals())PrepareSurfaceVisual(*visual);
    return *surface_passes_;
}
void NativeWorldScene::ConfigureDetails(const NativeDetailSourceCaps& caps)
{
    R_ASSERT(!Ready()&&!details_&&!details_configured_);R_ASSERT(caps.geometry_major>=1);
    detail_caps_=caps;details_configured_=true;
}
const NativeWorldMaterialSet::PassRecord& NativeWorldScene::BoundPass()const
{const auto* pass=materials_->PassForGroups(bound_);R_ASSERT2(pass,materials_->LastDiagnostic());return *pass;}
void NativeWorldScene::Draw(IRender_Visual& visual,const native_model::VisualData& data,const NativeModelDrawRange& range,CKinematics* skeleton)
{draw_.Draw(visual,data,range,skeleton,BoundPass());}
void NativeWorldScene::DrawLOD(IRender_Visual&,const native_model::VisualData&,float)
{FATAL("FLOD must be consumed by its dedicated native queue renderer");}
void NativeWorldScene::ForgetVisual(IRender_Visual* visual)
{if(host_)host_->ForgetVisual(visual);draw_.ForgetVisual(visual);}
const native_scene::Element* NativeWorldScene::Lookup(IRender_Visual& v,u32 slot)
{if(dynamic_cast<NativePS::CParticleEffect*>(&v))return particles_->Lookup(v,slot);return materials_->Lookup(v,slot);}
native_scene::Span<native_scene::TextureRank> NativeWorldScene::Textures(std::uint64_t id)const{return materials_->Textures(id);}
void NativeWorldScene::Bind(Binding binding,std::uint64_t id)
{
    switch(binding){
    case VertexProgram:bound_.vertex_shader=id;break;
    case PixelProgram:bound_.pixel_shader=id;break;
    case ConstantTable:bound_.constants=id;break;
    case StateBlock:bound_.state=id;break;
    case TextureList:bound_.texture_list=id;break;
    case SelectedElement:{const auto* record=materials_->ElementRecordById(u32(id));R_ASSERT(record&&!record->passes.empty());bound_=record->passes.front()->groups;break;}
    }
}
void NativeWorldScene::World(const Fmatrix& m){draw_.World(m);}
void NativeWorldScene::ObjectWetness(IRenderable* renderable)
{
    float encoded = 0;
    auto* object = dynamic_cast<CObject*>(renderable);
    if (!shadow_phase_ && object && g_pGamePersistent) {
        CObject* root = object->H_Root();
        if (root->ID() != u16(-1) && root->Ready() && !root->getDestroy() && root->Visual())
            encoded = 1.f + g_pGamePersistent->Environment().ObjectSurfaceWetness(*root);
    }
    draw_.ObjectWetness(encoded);
}
void NativeWorldScene::Projection(const Fmatrix& m){draw_.Projection(m);}
void NativeWorldScene::DepthRange(float a,float b){draw_.DepthRange(a,b);}
void NativeWorldScene::LightMaterial(float hemi,float sun){draw_.LightMaterial(BoundPass(),hemi,sun);}
native_scene::ElementId NativeWorldScene::Element(native_scene::VisualId id,u32 slot)
{const auto* e=Lookup(*host_->Visual(id),slot);R_ASSERT2(e,materials_->LastDiagnostic());return e->id;}
void NativeWorldScene::WorldIdentity(){draw_.ObjectWetness(0);World(Fidentity);}
HRESULT NativeWorldScene::Prepare(native_scene::ElementId id,NativeWorldVertexBufferDX11& vb,NativeWorldDrawDX11& draw,std::string& error)
{
    draw_.ObjectWetness(0);Bind(SelectedElement,id);return draw_.PrepareExternal(lod_layout_,vb,BoundPass(),draw,error);
}
void NativeWorldScene::BeginLoad()
{
    pApp->LoadBegin();
    core_.SetDeferredTextureLoading(true);
    core_.BeginTextureBatch();
    particles_->PrepareMaterials();
}
void NativeWorldScene::LoadTitle(const char* title){g_pGamePersistent->LoadTitle(title);}
void NativeWorldScene::LoadLevelMaterials(const std::vector<native_model::MaterialName>& names)
{std::string error;const bool valid=materials_->LoadLevel(names,error);R_ASSERT2(valid,error.c_str());}
void NativeWorldScene::UnloadLevelMaterials(){materials_->Clear();}
void NativeWorldScene::CreateLevelComponents(){wallmarks_=new NativeWorldWallmarksPass(*this);if(details_configured_)details_=new NativeWorldDetailsPass(*this,device_,core_,detail_caps_);}
void NativeWorldScene::LoadLevelDetails(){if(details_)details_->Load();}
void NativeWorldScene::UnloadLevelDetails(){if(details_)details_->Unload();}
void NativeWorldScene::DestroyLevelComponents(){delete wallmarks_;wallmarks_=nullptr;delete details_;details_=nullptr;}
void NativeWorldScene::LoadLevelLights(IReader& reader){lights_.Load(&reader);}
void NativeWorldScene::UnloadLevelLights(){lights_.Unload();}
void NativeWorldScene::EndLoad(){pApp->LoadEnd();}

const NativeWorldMaterialSet::PassRecord& NativeWorldScene::SpriteMaterial(const EffectShaderRef& shader){return NativeWorldEffectPass(shader);}
NativeWorldGeometryDX11::SurfacePass NativeWorldScene::SpriteTarget()
{
    // CLevel draws tracers/indicators after the renderer completed combine.
    const auto g=draw_.GPU().BorrowedTargets();const auto d=device_.BorrowedView();
    NativeWorldGeometryDX11::SurfacePass p;p.colors[0]=d.color;p.depth=g.depth_target;
    const HRESULT hr=draw_.GPU().CurrentSourceCull(p.cull);R_ASSERT2(SUCCEEDED(hr),draw_.GPU().LastDiagnostic());
    p.target_width=p.width=g.width;p.target_height=p.height=g.height;return p;
}
void NativeWorldScene::SpriteWorldIdentity(){WorldIdentity();}
