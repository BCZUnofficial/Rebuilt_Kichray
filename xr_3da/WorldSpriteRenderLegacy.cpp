#include "stdafx.h"
#include "WorldSpriteRenderLegacy.h"
#include "EnvironmentEffectsRenderLegacy.h"
#include <cstddef>

WorldSpriteRenderLegacy::WorldSpriteRenderLegacy()
{
    static_assert(sizeof(EnvironmentEffectVertex)==sizeof(FVF::LIT),"source world sprite stride");
    static_assert(offsetof(EnvironmentEffectVertex,p)==offsetof(FVF::LIT,p),"source position");
    static_assert(offsetof(EnvironmentEffectVertex,color)==offsetof(FVF::LIT,color),"source color");
    static_assert(offsetof(EnvironmentEffectVertex,t)==offsetof(FVF::LIT,t),"source UV");
    geometry.create(FVF::F_LIT,RCache.Vertex.Buffer(),RCache.QuadIB);
}
void WorldSpriteRenderLegacy::Release(){WorldSpriteRenderLegacy* self=this;xr_delete(self);}
EnvironmentEffectVertex* WorldSpriteRenderLegacy::Lock(u32 count,u32& offset)
{return static_cast<EnvironmentEffectVertex*>(RCache.Vertex.Lock(count,geometry->vb_stride,offset));}
void WorldSpriteRenderLegacy::Unlock(u32 count){RCache.Vertex.Unlock(count,geometry->vb_stride);}
void WorldSpriteRenderLegacy::Render(const EffectShaderRef& shader,u32 offset,u32 count,bool strip,bool cull_none)
{
    R_ASSERT(shader);auto& legacy=static_cast<EffectShaderLegacy&>(*shader.get());
    if(cull_none)RCache.set_CullMode(CULL_NONE);
    RCache.set_xform_world(Fidentity);
    RCache.set_Shader(legacy.shader);
    RCache.set_Geometry(geometry);
    RCache.Render(strip?D3DPT_TRIANGLESTRIP:D3DPT_TRIANGLELIST,offset,0,count,0,strip?count-2:count/2);
    if(cull_none)RCache.set_CullMode(CULL_CCW);
}
