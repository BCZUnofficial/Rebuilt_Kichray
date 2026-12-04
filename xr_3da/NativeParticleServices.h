#pragma once
#include "FBasicVisual.h"
#include "ParticleCustom.h"
#include "IEnvironmentEffectsRender.h"
#include "FVF.h"
#include "psystem.h"

namespace NativePS {class CParticleEffect;class CParticleGroup;}

// Mandatory native owner. PAPI simulation itself calls the real shared
// ParticleManager(), not this service. Library definitions/effects retain
// material references; the service and its factory outlive every such owner.
class INativeParticleServices
{
public:
    virtual ~INativeParticleServices(){}
    virtual IEffectShader* CreateMaterial(const char* shader,const char* textures)=0;
    // Source group children are effects only (model_CreatePE), never groups.
    virtual NativePS::CParticleEffect* CreateEffect(const char* name)=0;
    virtual void DeleteVisual(IRender_Visual*&)=0;
    // Destruction notification only: forget pointer/ID/cache before reuse.
    // Do not read the derived visual or delete it again in this callback.
    virtual void DestroyedVisual(IRender_Visual*)=0;
    virtual void OnDeviceCreate(NativePS::CParticleEffect&)=0;
    virtual void OnDeviceDestroy(NativePS::CParticleEffect&)=0;
    // Source reserves p_cnt*4*4 records, then unlocks only generated records.
    // Each record is the unchanged FVF::LIT24B. Ring Flush belongs to the frame.
    virtual FVF::LIT* Lock(NativePS::CParticleEffect&,u32 maximum_vertices,u32& offset)=0;
    virtual void Unlock(NativePS::CParticleEffect&,u32 written_vertices)=0;
    virtual void WorldIdentity()=0;
    // Caller already selected source E0/E1/E4 and its current material pass.
    // Execute indexed QuadIB triangles, source cull, and restore cull CCW.
    virtual void Draw(NativePS::CParticleEffect&,u32 offset,u32 vertices,u32 triangles,u32 source_cull)=0;
};
