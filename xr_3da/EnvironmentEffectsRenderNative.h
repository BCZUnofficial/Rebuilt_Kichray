#ifndef XR_ENVIRONMENT_EFFECTS_RENDER_NATIVE_H
#define XR_ENVIRONMENT_EFFECTS_RENDER_NATIVE_H
#pragma once
#include "IEnvironmentEffectsRender.h"

struct NativeMaterialDX11;
class NativeDetailModelDX11;

class EffectShaderNative : public IEffectShader
{
    u32 references;
public:
    NativeMaterialDX11* material;
    EffectShaderNative(LPCSTR name, LPCSTR texture);
    virtual ~EffectShaderNative();
    virtual void AddRef();
    virtual void Release();
    virtual bool IsValid() const;
};

class RainRenderNative : public IRainRender
{
    struct Impl;
    Impl* impl;
public:
    RainRenderNative();
    virtual ~RainRenderNative();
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
    virtual bool DetailedImpacts() const override;
    virtual void SubmitImpacts(const RainImpactInstance* impacts, u32 count, u32 color) override;
};

class LensFlareRenderNative : public ILensFlareRender
{
    struct Impl;
    Impl* impl;
public:
    LensFlareRenderNative();
    virtual ~LensFlareRenderNative();
    virtual void Release();
    virtual void CreateGeometry();
    virtual void DestroyGeometry();
    virtual EnvironmentEffectVertex* Begin(u32 maximumFlares);
    virtual void End(const EffectShaderRef* shaders, u32 count);
};

class ThunderboltModelNative : public IThunderboltModel
{
public:
    NativeDetailModelDX11* model;
    explicit ThunderboltModelNative(IReader* reader);
    virtual ~ThunderboltModelNative();
    virtual void Release();
};

class ThunderboltRenderNative : public IThunderboltRender
{
    struct Impl;
    Impl* impl;
public:
    ThunderboltRenderNative();
    virtual ~ThunderboltRenderNative();
    virtual void Release();
    virtual void CreateGeometry();
    virtual void DestroyGeometry();
    virtual void RenderModel(IThunderboltModel& model, Fmatrix& transform, float dv);
    virtual EnvironmentEffectVertex* BeginGradients();
    virtual void EndGradients(const EffectShaderRef& top, const EffectShaderRef& center);
};

#endif
