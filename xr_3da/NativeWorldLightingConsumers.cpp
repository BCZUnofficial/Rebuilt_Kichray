#include "stdafx.h"
#include "NativeWorldLightingConsumers.h"
#include "NativeWorldScene.h"
#include "NativeWorldSurfacePasses.h"
#include "NativeWorldDetailsPass.h"

NativeWorldLightingConsumers::NativeWorldLightingConsumers(NativeWorldScene& scene):scene_(scene){}
void NativeWorldLightingConsumers::Emissive(){scene_.SurfacePasses().Emissive();}
void NativeWorldLightingConsumers::SunDetails(){R_ASSERT(scene_.Details());scene_.Details()->Render();}
void NativeWorldLightingConsumers::BeginTranslucentSun(native_sun::Cascade cascade,const native_sun::Plan& plan)
{scene_.LightPasses().BeginTranslucentSun(cascade,plan);}
void NativeWorldLightingConsumers::BeginTranslucentSpot(NativeSceneLight& light)
{scene_.LightPasses().BeginTranslucentSpot(light);}
void NativeWorldLightingConsumers::SpecialCasters(){scene_.Host().RenderGraph(1);}
void NativeWorldLightingConsumers::SortedCasters(){scene_.Host().RenderQueue(native_scene::Sorted);}
void NativeWorldLightingConsumers::Indirect(NativeSceneLight& light){scene_.LightPasses().RenderIndirect(light);}
