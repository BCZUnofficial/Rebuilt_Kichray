#pragma once
#include "IEnvironmentEffectsRender.h"
#include "NativeWallmarkMaterial.h"
#include "NativeWorldMaterialSet.h"
class NativeWorldScene;

// Weak canonical shader registry. Each shader owns its CPU recipes and retained
// textures independently of level material lifetime. The last external/mark
// reference evicts borrowed draw bindings before releasing those textures.
class NativeWorldEffectMaterials
{
public:
    NativeWorldEffectMaterials(NativeWorldScene&,NativeWorldMaterialLibrary&,NativeRenderResourcesDX11&,
                              const native_world_material::Options&,bool static_sun);
    ~NativeWorldEffectMaterials();
    IEffectShader* Create(const char* shader,const char* textures,bool prepare_sprite=true);
    void PrepareAll();
private:
    struct Impl;Impl* impl_;
};
const NativeWorldMaterialSet::PassRecord& NativeWorldEffectPass(const EffectShaderRef&,u32 element=0);
const NativeWorldMaterialSet::PassRecord& NativeWorldEffectPass(const NativeWallmarkMaterialRef&,u32 element=0);
NativeWallmarkMaterialRef NativeWorldWallmarkMaterial(const EffectShaderRef&);
const native_model::VisualData& NativeWorldEffectSource(const EffectShaderRef&);
