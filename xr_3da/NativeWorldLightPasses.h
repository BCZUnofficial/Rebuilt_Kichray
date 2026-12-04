#pragma once
#include "NativeWorldLightingDX11.h"
#include "NativeSceneLights.h"
#include "NativeSunPlan.h"

class NativeWorldScene;
class NativeWorldQueriesDX11;
// Required remaining scene consumers. There is deliberately no default/no-op
// implementation: a full frame must supply the actual source passes.
class INativeWorldLightConsumers
{
public:
    virtual ~INativeWorldLightConsumers(){}
    virtual void Emissive()=0;
    virtual void SunDetails()=0;
    virtual void BeginTranslucentSun(native_sun::Cascade,const native_sun::Plan&)=0;
    virtual void BeginTranslucentSpot(NativeSceneLight&)=0;
    virtual void SpecialCasters()=0;
    virtual void SortedCasters()=0;
    virtual void Indirect(NativeSceneLight&)=0;
};

// Engine-facing source light/shadow execution. Owns all native GPU targets,
// queries and per-light spot matrices; CPU light identity remains in the scene.
// This does not unlock gameplay while other frame consumers are unfinished.
class NativeWorldLightPasses
{
public:
    struct Statistics {std::uint64_t atlas_used=0,atlas_merged=0,final_clip=0,visible_lights=0,shadowed=0,unshadowed=0;};
    NativeWorldLightPasses(NativeWorldScene&,NativeDeviceDX11&,NativeRenderResourcesDX11&);
    ~NativeWorldLightPasses();
    void Create(const NativeWorldLightingProfileDX11&,bool depth_bounds_supported,bool defer_queries=false);
    void CreateQueries(); // Source startup places this after PSLibrary.OnCreate.
    void ResetBegin();void ResetEnd();
    void BeforeLevelUnload();
    void LoadLevelWater();
    bool VisiblePlanarWater(float& height, float& nearest) const;
    bool StepWaterHeight(const Fvector& foot,float& surfaceY) const;
    void WaitPreviousFrame();
    void PreparePackages();
    void FlushPreviousShadows();
    void RenderRain(INativeWorldLightConsumers&); // After wallmarks, before all lights.
    ID3D11ShaderResourceView* BorrowedPuddleLayer() const;
    NativeLevelWaterViewDX11 BorrowedLevelWater() const;
    void RenderSun(INativeWorldLightConsumers&,native_sun::Cascade);
    void RenderSunFiltered(INativeWorldLightConsumers&);
    void BlendSun();
    void RenderSunShafts(INativeWorldLightConsumers&); // After all surface-sun consumers.
    void CountVisibleSun();
    void RenderLocal(INativeWorldLightConsumers&,bool pending);
    void BeginAccumulator(INativeWorldLightConsumers&);
    // Enter the source transparent color stage without restarting the active
    // shadow phase, clearing depth, changing matrices, or restoring cull.
    void BeginTranslucentSun(native_sun::Cascade,const native_sun::Plan&);
    void BeginTranslucentSpot(NativeSceneLight&);
    void RenderIndirect(NativeSceneLight&);
    void OptimizeCombineStencil();
    void CompositeSunShafts(std::uint32_t frame,ID3D11ShaderResourceView* tonemap,
        ID3D11RenderTargetView* low);
    xr_vector<Fbox>* BeginSunReceiverCollection();
    NativeWorldLightingDX11& GPU();
    NativeWorldQueriesDX11& Queries();
    const Statistics& Stats()const;
    void ResetStats();
private:
    struct Impl;Impl* impl_;
    NativeWorldLightPasses(const NativeWorldLightPasses&)=delete;
    NativeWorldLightPasses& operator=(const NativeWorldLightPasses&)=delete;
};
