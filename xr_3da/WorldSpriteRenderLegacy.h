#pragma once
#include "IWorldSpriteRender.h"
#include "Shader.h"

class WorldSpriteRenderLegacy : public IWorldSpriteRender
{
    ref_geom geometry;
public:
    WorldSpriteRenderLegacy();
    void Release() override;
    EnvironmentEffectVertex* Lock(u32 count,u32& offset) override;
    void Unlock(u32 count) override;
    void Render(const EffectShaderRef&,u32 offset,u32 count,bool strip,bool cull_none) override;
};
