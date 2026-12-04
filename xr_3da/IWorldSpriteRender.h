#pragma once
#include "IEnvironmentEffectsRender.h"

// World-space position, packed color and UV are the original FVF::LIT layout.
// CPU billboard construction and bullet simulation stay in the game.
class IWorldSpriteRender
{
public:
    virtual ~IWorldSpriteRender() {}
    virtual void Release() = 0;
    virtual EnvironmentEffectVertex* Lock(u32 maximum_vertices,u32& offset) = 0;
    virtual void Unlock(u32 used_vertices) = 0;
    virtual void Render(const EffectShaderRef&,u32 offset,u32 vertices,
        bool triangle_strip,bool cull_none) = 0;
};
