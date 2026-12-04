#ifndef XR_ENVIRONMENT_EFFECTS_RENDER_LEGACY_H
#define XR_ENVIRONMENT_EFFECTS_RENDER_LEGACY_H
#pragma once
#include "IEnvironmentEffectsRender.h"
#include "shader.h"
#include "render.h"
#include "IRenderDetailModel.h"

class EffectShaderLegacy : public IEffectShader
{
    u32 references;
public:
    ref_shader shader;
    EffectShaderLegacy(LPCSTR name, LPCSTR texture);
    virtual void AddRef();
    virtual void Release();
    virtual bool IsValid() const;
};

class RainRenderLegacy : public IRainRender
{
    // Same resource/member release order as CEffect_Rain in SoC.
    ref_shader SH_Rain;
    ref_geom hGeom_Rain;
    IRender_DetailModel* DM_Drop;
    ref_geom hGeom_Drops;
    u32 rainOffset, vertexOffset, indexOffset, vertexCapacity, indexCapacity;
    IRender_DetailModel::fvfVertexOut* vertices;
    u16* indices;
    void LockDrops();
public:
    RainRenderLegacy();
    virtual void Release();
    virtual void Initialize(IReader* model);
    virtual void DestroyDropModel();
    virtual const Fsphere& DropBounds() const;
    virtual EnvironmentEffectVertex* BeginRain(u32 vertexCount);
    virtual void EndRain(u32 vertexCount);
    virtual void BeginDrops(u32 capacity);
    virtual void TransferDrop(Fmatrix& transform, u32 color, u32 index);
    virtual void FlushDrops();
    virtual void EndDrops(u32 count);
};

class LensFlareRenderLegacy : public ILensFlareRender
{
    ref_geom hGeom;
    u32 offset;
public:
    virtual void Release();
    virtual void CreateGeometry();
    virtual void DestroyGeometry();
    virtual EnvironmentEffectVertex* Begin(u32 maximumFlares);
    virtual void End(const EffectShaderRef* shaders, u32 count);
};

class ThunderboltModelLegacy : public IThunderboltModel
{
public:
    IRender_DetailModel* model;
    explicit ThunderboltModelLegacy(IReader* reader);
    virtual ~ThunderboltModelLegacy();
    virtual void Release();
};

class ThunderboltRenderLegacy : public IThunderboltRender
{
    ref_geom hGeom_model;
    ref_geom hGeom_gradient;
    u32 offset;
public:
    virtual void Release();
    virtual void CreateGeometry();
    virtual void DestroyGeometry();
    virtual void RenderModel(IThunderboltModel& model, Fmatrix& transform, float dv);
    virtual EnvironmentEffectVertex* BeginGradients();
    virtual void EndGradients(const EffectShaderRef& top, const EffectShaderRef& center);
};
#endif
