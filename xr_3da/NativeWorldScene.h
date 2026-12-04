#pragma once
#include "NativeWorldLevel.h"
#include "NativeSceneLights.h"
#include "NativeWorldDrawContextDX11.h"
#include "NativeWorldMaterialLibrary.h"
#include "NativeWorldLodDrawDX11.h"
#include "NativeWorldCombineDX11.h"
#include "NativeDetailManager.h"
#include "NativeWorldSpritesDX11.h"
#include <memory>
class NativeWorldLightPasses;
class NativeWorldCombinePass;
class NativeWorldSurfacePasses;
class NativeWorldDetailsPass;
class NativeWorldEffectMaterials;
class NativeWorldWallmarksPass;
class NativeWorldFrame;
class NativeWorldLightingConsumers;
class NativeWorldParticles;
class NativeWorldEffects;
class NativeWorldPostProcessPass;
struct NativeWorldLightingProfileDX11;

// The native geometry boundary. Lighting/effect phases are separate consumers;
// owning this service does not enable an incomplete game-world frame.
class NativeWorldScene final : public INativeModelRender, public INativeSceneMaterials,
                               public INativeLevelServices, public pureFrame,
                               public INativeWorldLodDrawContextDX11,public INativeWorldSpritesHost
{
public:
    NativeWorldScene(IRender_interface&,NativeDeviceDX11&,NativeRenderResourcesDX11&);
    ~NativeWorldScene();
    void Create();
    void Load(IReader&,const CDB::MODEL*,const CDB::TRI*);
    void Unload();
    void FinishTextureLoad();
    void ResetBegin();void ResetEnd();
    void Frame();
    void OnFrame() override;
    void Calculate();
    void Render(bool source_menu_requested,bool source_level_and_hud_ready);
    void PrepareVisibility();
    void ConfigurePhase(bool normal,bool priority0,bool priority1,bool capture_wallmarks=false);
    // Phase collection and consumption remain explicit. The full renderer must
    // place light queries/details/lighting between the corresponding consumers.
    void CollectMain(bool capture_wallmarks,xr_vector<Fbox>* sun_receivers);
    void BeginGeometry();void EndGeometry();
    void BeginGeometryFrame();void PrepareGeometry();
    void DrawOpaque();void DrawHUD();void DrawLODs(bool setup_zb=true,bool clear=true);
    void PrepareVisual(IRender_Visual&);
    void PrepareShadowVisual(IRender_Visual&);
    NativeWorldLightPasses& CreateLightPasses(const NativeWorldLightingProfileDX11&,bool depth_bounds_supported);
    NativeWorldCombinePass& CreateCombinePass(const NativeWorldCombineDX11::Options&);
    NativeWorldSurfacePasses& CreateSurfacePasses();
    void ConfigureDetails(const NativeDetailSourceCaps&);
    NativeWorldDetailsPass* Details(){return details_;}
    NativeWorldWallmarksPass* Wallmarks(){return wallmarks_;}
    NativeWorldSpritesDX11& Sprites(){R_ASSERT(sprites_);return *sprites_;}
    NativeWorldEffectMaterials& Effects(){R_ASSERT(effects_);return *effects_;}
    NativeWorldParticles& Particles(){R_ASSERT(particles_);return *particles_;}
    NativeWorldEffects& FrameEffects(){R_ASSERT(frame_effects_);return *frame_effects_;}
    NativeWorldPostProcessPass& PostProcess(){R_ASSERT(postprocess_);return *postprocess_;}
    const NativeWorldMaterialSet::PassRecord& CurrentPass()const{return BoundPass();}
    NativeWorldLightPasses& LightPasses(){R_ASSERT(light_passes_);return *light_passes_;}
    NativeWorldCombinePass& CombinePass(){R_ASSERT(combine_pass_);return *combine_pass_;}
    NativeWorldSurfacePasses& SurfacePasses(){R_ASSERT(surface_passes_);return *surface_passes_;}
    IRender_interface& Facade(){return facade_;}
    bool CollectWallmarks()const{return collect_wallmarks_;}
    void CollectWallmarks(bool enabled){collect_wallmarks_=enabled;}
    const NativeWorldMaterialSet::PassRecord& SpriteMaterial(const EffectShaderRef&) override;
    NativeWorldGeometryDX11::SurfacePass SpriteTarget() override;
    void SpriteWorldIdentity() override;
    NativeSceneEngineHost& Host(){return *host_;}
    NativeWorldLevel& Level(){return *level_;}
    NativeSceneLightOwner& Lights(){return lights_;}
    NativeWorldMaterialSet& Materials(){return *materials_;}
    NativeWorldDrawContextDX11& DrawContext(){return draw_;}
    bool Ready()const{return level_->GeometryReady();}
    bool ShadowPhase()const override{return shadow_phase_;}
    void Draw(IRender_Visual&,const native_model::VisualData&,const NativeModelDrawRange&,CKinematics*) override;
    void DrawLOD(IRender_Visual&,const native_model::VisualData&,float) override;
    void ForgetVisual(IRender_Visual*) override;
    const native_scene::Element* Lookup(IRender_Visual&,u32) override;
    native_scene::Span<native_scene::TextureRank> Textures(std::uint64_t)const override;
    void Bind(Binding,std::uint64_t) override;
    void World(const Fmatrix&) override;
    void ObjectWetness(IRenderable*) override;
    void Projection(const Fmatrix&) override;
    void DepthRange(float,float) override;
    void LightMaterial(float,float) override;
    native_scene::ElementId Element(native_scene::VisualId,u32 source_slot) override;
    void WorldIdentity() override;
    std::uint32_t RainSurfaceFlags(native_scene::VisualId) override;
    HRESULT Prepare(native_scene::ElementId,NativeWorldVertexBufferDX11&,NativeWorldDrawDX11&,std::string&) override;
private:
    IRender_interface& facade_;
    NativeDeviceDX11& device_;
    NativeRenderResourcesDX11& core_;
    NativeSceneVisibilityContext visibility_;
    NativeWorldMaterialLibrary library_;
    native_world_material::Options options_;
    NativeSceneLightSettings light_settings_{};
    NativeSceneLightOwner lights_;
    NativeSceneLightingBridge lighting_;
    NativeWorldDrawContextDX11 draw_;
    NativeWorldLodDrawDX11 lod_;
    native_model::VertexBuffer lod_layout_;
    std::unique_ptr<NativeWorldMaterialSet> materials_;
    // Source CKinematics destruction re-enters the facade to delete its LOD.
    // Keep the owning pointer published until the pool destructor finishes.
    NativeWorldLevel* level_=nullptr;
    std::unique_ptr<NativeSceneEngineHost> host_;
    native_scene::GroupIdentity bound_{};
    bool created_=false,shadow_phase_=false,translucent_shadows_=false;
    NativeWorldLightPasses* light_passes_=nullptr;
    NativeWorldCombinePass* combine_pass_=nullptr;
    NativeWorldSurfacePasses* surface_passes_=nullptr;
    NativeWorldDetailsPass* details_=nullptr;
    NativeWorldWallmarksPass* wallmarks_=nullptr;
    NativeWorldEffectMaterials* effects_=nullptr;
    NativeWorldSpritesDX11* sprites_=nullptr;
    NativeWorldParticles* particles_=nullptr;
    NativeWorldEffects* frame_effects_=nullptr;
    NativeWorldPostProcessPass* postprocess_=nullptr;
    NativeWorldLightingConsumers* frame_lighting_=nullptr;
    NativeWorldFrame* frame_=nullptr;
    bool collect_wallmarks_=true;
    NativeDetailSourceCaps detail_caps_{};
    bool details_configured_=false;
    void UpdateSettings();
    void __stdcall CalculateHOM();
    const NativeWorldMaterialSet::PassRecord& BoundPass()const;
    void PrepareShadowMesh(IRender_Visual&,const native_model::VisualData&);
    void PrepareSurfaceMesh(IRender_Visual&,const native_model::VisualData&);
    void PrepareSurfaceVisual(IRender_Visual&);
    void BeginLoad() override;
    void LoadTitle(const char*) override;
    void LoadLevelMaterials(const std::vector<native_model::MaterialName>&) override;
    void UnloadLevelMaterials() override;
    void CreateLevelComponents() override;
    void LoadLevelDetails() override;
    void UnloadLevelDetails() override;
    void DestroyLevelComponents() override;
    void LoadLevelLights(IReader&) override;
    void UnloadLevelLights() override;
    void EndLoad() override;
};

// Same owner used by the renderer's model/visibility entry points.
NativeWorldScene& NativeGeometryScene();
