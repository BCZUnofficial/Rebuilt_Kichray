#pragma once
#include "NativeSceneVisibility.h"
#include "NativeSceneGraph.h"
#include "NativeSceneOrder.h"

namespace native_shadow_static {struct Input;struct Plan;}

// Implemented by the independent native material/GPU owner. Lookup and texture
// rank access are CPU-only, including unsupported elements that are not drawn.
// Each binding identity has its own domain; no D3D9 or D3D11 handle is a key.
class INativeSceneMaterials
{
public:
    enum Binding { VertexProgram,PixelProgram,ConstantTable,StateBlock,TextureList,SelectedElement };
    virtual ~INativeSceneMaterials() {}
    virtual const native_scene::Element* Lookup(IRender_Visual&,u32 source_slot)=0;
    virtual native_scene::Span<native_scene::TextureRank> Textures(std::uint64_t id) const=0;
    virtual void Bind(Binding,std::uint64_t id)=0;
    virtual void World(const Fmatrix&)=0;
    virtual void ObjectWetness(IRenderable*) {}
    virtual void Projection(const Fmatrix&)=0;
    virtual void DepthRange(float minimum,float maximum)=0;
    // Owner resolves bound s_base and its authored material. No sampler means
    // no constant update; null object leaves previous hemi/sun as in R2.
    virtual void LightMaterial(float source_hemi,float source_sun)=0;
};

// Mandatory source CPU light/ROS service, not a fallback lighting approximation.
// ROS instances must belong to this native implementation. Spatial Light()
// accepts the shared IRender_Light boundary, never a legacy light* cast.
class INativeSceneLighting
{
public:
    virtual ~INativeSceneLighting() {}
    virtual void UpdateROS(IRender_ObjectSpecific&,IRenderable&)=0;
    virtual void SmoothROS(IRender_ObjectSpecific&,IRenderable&)=0;
    virtual float Hemi(IRender_ObjectSpecific&)=0;
    virtual float Sun(IRender_ObjectSpecific&)=0;
    virtual void UpdateLights()=0;
    virtual float LightLOD(IRender_Light&)=0;
    virtual vis_data& LightHOM(IRender_Light&)=0;
    virtual void AddLight(IRender_Light&)=0;
};

class NativeSceneVisibilityContext final : public native_scene_visibility::VisibilityHost
{
public:
    u32 Frame() const override;
    const Fvector& Camera() const override;
    Fmatrix& FullTransform() override;
    bool MainMenuActive() const override;
    int Random(int minimum,int maximum) override;
    void BeginHOM() override;
    void EndHOM() override;
};

// Engine-facing owner: current visual IDs, source queues, portal traversal and
// graph context. The level/HOM, materials, lights and facade outlive this object.
// Visual deletion must call ForgetVisual before pointer reuse. ClearGraphs is
// an explicit level teardown, invalidating all visual IDs after draining every
// queue; it is never an implicit frame-start queue reset.
class NativeSceneEngineHost
{
public:
    struct LodItem {native_scene::VisualId visual;float distance_squared,ssa;};
    typedef void (*StaticFeedback)(void*,native_scene::VisualId);
    NativeSceneEngineHost(IRender_interface&,native_scene_visibility::PortalScene&,
        native_scene_visibility::Hom&,INativeSceneMaterials&,INativeSceneLighting&);
    ~NativeSceneEngineHost();
    void BuildLevelTree(const xr_vector<IRender_Visual*>& visuals);
    void ForgetVisual(IRender_Visual*);
    IRender_Visual* Visual(native_scene::VisualId) const;
    IRender_Visual* FindVisual(native_scene::VisualId) const;
    u32 VisualGeneration() const;
    void ClearGraphs();
    void Calculate(const native_scene::CameraSettings&);
    void ConfigurePhase(bool normal,bool priority0,bool priority1,bool capture_wallmarks=false);
    void SetDistortion(bool);
    void SetTransform(Fmatrix* borrowed);
    void SetObject(IRenderable*);
    void SetHUD(bool);bool GetHUD() const;
    void SetInvisible(bool);
    void SetRecorder(xr_vector<Fbox>* borrowed);
    void SetFeedback(StaticFeedback,void* context,u32 breakpoint);
    void ResetStaticCounter();u32 StaticCounter() const;
    u32 CurrentMarker()const;void AdvanceMarker();
    void InsertStatic(IRender_Visual*);
    bool HasOpaque(u32 priority)const;
    void AddVisual(IRender_Visual*);
    void AddGeometry(IRender_Visual*);
    // Source-compatible second argument is unused; ConfigurePhase owns phase.
    void Main(const Fmatrix& view_projection,bool fportals);
    bool ShadowStaticInput(IRender_Sector*,native_shadow_static::Input&) const;
    bool Subspace(IRender_Sector*,const CFrustum&,const Fmatrix&,const Fvector&,bool dynamic,bool precise=false,
        const native_shadow_static::Plan* prepared=nullptr);
    void RenderGraph(u32 priority,bool clear=true);
    void RenderHUD();
    void RenderQueue(native_scene::Queue);
    std::size_t QueueSize(native_scene::Queue) const;
    // Dedicated FLOD renderer consumes source distance/SSA and original data.
    // It is not substituted by child meshes or a generic mesh Render call.
    const xr_vector<LodItem>& Lods() const;
    void ClearLods();
    const native_scene::CameraThresholds& Thresholds() const;
    native_scene_visibility::PortalTraversal& Portals();
private:
    struct Impl;Impl* impl_;
    NativeSceneEngineHost(const NativeSceneEngineHost&)=delete;
    NativeSceneEngineHost& operator=(const NativeSceneEngineHost&)=delete;
};
