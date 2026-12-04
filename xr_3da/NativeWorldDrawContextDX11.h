#pragma once
#include "NativeWorldGeometryDX11.h"
#include "NativeWorldResourcesDX11.h"
#include "NativeWorldGlobalsDX11.h"
#include "NativeWorldSkinStreamDX11.h"
#include "NativeWorldMaterialSet.h"
#include "NativeWaterWeather.h"
#include "NativeWaterStepRipples.h"
class NativeWaterImpactSprites;

// Geometry pass execution only. The CPU scene owns selection/order; this
// executor never admits an unsupported forward effect into the G-buffer.
class NativeWorldDrawContextDX11
{
public:
    NativeWorldDrawContextDX11(NativeDeviceDX11&,NativeRenderResourcesDX11&);
    ~NativeWorldDrawContextDX11();
    void Create(u32 stream_bytes,NativeWorldAlbedoDX11 profile,bool hardware_shadow);
    void ResetBegin();void ResetEnd(u32 stream_bytes);
    // Source frame begin flushes streams once. Phase setup and MRT binding
    // remain separate so a second geometry phase preserves the first depth.
    void FrameBegin();void PrepareScene();
    const native_water::Weather& WaterWeather() const { return water_weather_; }
    void AddWaterStep(const Fvector& surface,float strength,float birthTime);
    void AddWaterImpact(const Fvector& surface,native_water::StepRipples::Source source,float birthTime);
    void AddWaterBubbles(const Fvector& start,const Fvector& end,float birthTime);
    void DrawWaterBubbles();
    void Begin();void End();
    void SuspendGeometry();
    void BeginShadow(const NativeWorldGeometryDX11::ShadowPass&,const Fmatrix& view,const Fmatrix& projection);
    void EndShadow();
    void BeginSurface(const NativeWorldGeometryDX11::SurfacePass&,const Fmatrix& view,const Fmatrix& projection);
    void EndSurface();
    bool Active()const{return active_;}
    bool ShadowActive()const{return active_&&shadow_;}
    const NativeWorldGeometryDX11::ShadowPass& ShadowTarget()const{return shadow_target_;}
    void CopyTransforms(Fmatrix& view,Fmatrix& projection)const{view.set(view_);projection.set(projection_);}
    void World(const Fmatrix&);
    void View(const Fmatrix&);
    void Projection(const Fmatrix&);
    void DepthRange(float minimum,float maximum);
    void LightMaterial(const NativeWorldMaterialSet::PassRecord&,float hemi,float sun);
    void CopyMaterial(float (&out)[4])const;
    void ObjectWetness(float encoded);
    void CameraRain(const NativeHudRainSamples& samples, float owner_film)
    {
        constants_.hud_rain = samples;
        constants_.native_wetness[1] = owner_film;
    }
    void Prepare(IRender_Visual&,const native_model::VisualData&,const native_model::Mesh&,
                 const NativeWorldMaterialSet::PassRecord&);
    void ForgetVisual(IRender_Visual*);
    void PrepareRainHierarchy(IRender_Visual&,IRender_Visual* const* children,std::size_t count);
    bool RainFoliage(IRender_Visual*)const;
    void CollectUnusedMeshes();
    void Draw(IRender_Visual&,const native_model::VisualData&,const NativeModelDrawRange&,
              CKinematics*,const NativeWorldMaterialSet::PassRecord&);
    HRESULT PrepareExternal(const native_model::VertexBuffer& layout,NativeWorldVertexBufferDX11&,
        const NativeWorldMaterialSet::PassRecord&,NativeWorldDrawDX11&,std::string& error);
    // Prewarm external geometry before scene submit; no constants or draw.
    HRESULT PrepareExternalSources(const native_model::VertexBuffer& layout,NativeWorldVertexBufferDX11&,
        const NativeWorldMaterialSet::PassRecord&,std::string& error);
    void ClearLevelResources();
    void ForgetMaterialOwner(std::uint64_t);
    NativeWorldGeometryDX11& GPU(){return gpu_;}
    // Additional static views share the level's immutable GPU vertex/index banks.
    bool LevelMesh(const native_model::Mesh& mesh,NativeWorldMeshBindingDX11& binding,std::string& error)
    {return resources_.Mesh(mesh,binding,error);}
    NativeWorldVertexStreamDX11& VertexStream(){return stream_;}
private:
    NativeWorldGeometryDX11 gpu_;
    NativeWorldResourcesDX11 resources_;
    NativeWorldVertexStreamDX11 stream_;
    NativeWorldSkinStreamDX11 software_;
    NativeWorldGlobalsDX11 globals_;
    native_water::Weather water_weather_;
    native_water::StepRipples water_steps_;
    NativeWaterImpactSprites* impact_sprites_;
    u32 water_weather_frame_=u32(-1);
    NativeTreeFrameCache trees_;
    native_model::VertexBuffer software_layout_;
    NativeWorldConstantsDX11 constants_{};
    NativeWorldGeometryDX11::ShadowPass shadow_target_;
    Fmatrix world_,view_,projection_;
    NativeWorldAlbedoDX11 profile_=NativeWorldAlbedoDX11::MixedRGBA8;
    std::uint64_t constant_table_=0;
    std::uint64_t constant_owner_=0;
    bool matrix_dirty_=true,active_=false,shadow_=false,surface_=false;
    struct PreparedCache;PreparedCache* prepared_;
    void Check(HRESULT);
    void ApplyConstants(const NativeWorldMaterialSet::PassRecord&);
    void UpdateMatrices();
};
