#pragma once
#include "IWorldSpriteRender.h"
#include "NativeWorldDrawContextDX11.h"

class INativeWorldSpritesHost
{
public:
    virtual ~INativeWorldSpritesHost() {}
    virtual const NativeWorldMaterialSet::PassRecord& SpriteMaterial(const EffectShaderRef&) = 0;
    // CLevel::OnRender calls indicators/tracers after the complete world render,
    // before HUD UI. The target is the source final output + its current depth.
    virtual NativeWorldGeometryDX11::SurfacePass SpriteTarget() = 0;
    virtual void SpriteWorldIdentity() = 0;
};

// Scene-owned GPU storage shared by logical sprite geometry references. The
// scene and host outlive every reference; reset detaches before shared-ring reset.
class NativeWorldSpritesDX11
{
public:
    NativeWorldSpritesDX11(NativeWorldDrawContextDX11&,INativeWorldSpritesHost&);
    ~NativeWorldSpritesDX11();
    void Create();
    void ResetBegin();
    void ResetEnd();
    void BeforeMaterialClear(); // after gameplay references are destroyed
    void Prepare(const EffectShaderRef&); // source resource creation, never in submit
    IWorldSpriteRender* CreateGeometry();
private:
    struct Impl;Impl* impl_;
};
