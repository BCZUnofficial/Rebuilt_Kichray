#include "stdafx.h"
#include "NativeWorldEffectMaterials.h"
#include "NativeWorldScene.h"
#include "NativeWorldSpritesDX11.h"
#include <map>
#include <memory>

namespace {
struct EffectMaterial final:IEffectShader,INativeWallmarkMaterial
{
    struct Owner{virtual void Retiring(EffectMaterial&)=0;};
    Owner& owner;u32 references=1;
    bool prepare_sprite=false;
    NativeWorldMaterialSet materials;
    native_model::VisualData source;
    std::string canonical;
    const NativeWorldMaterialSet::ElementRecord* elements[6]={};
    EffectMaterial(Owner& o,NativeWorldMaterialLibrary& l,NativeRenderResourcesDX11& c,const native_world_material::Options& options,bool sun,
                   const char* shader,const char* textures):owner(o),materials(l,c,options,sun)
    {
        source.texture_override=true;source.shader=shader;source.texture=textures?textures:"$null";
        std::string error;const bool valid=materials.Prepare(source,error);R_ASSERT2(valid,error.c_str());
        canonical=materials.CanonicalKey(source);
        for(u32 i=0;i<6;++i)if(const auto* e=materials.Lookup(source,i))elements[i]=materials.ElementRecordById(e->id);
    }
    void AddRef()override{++references;}
    void Release()override{R_ASSERT(references);if(!--references){owner.Retiring(*this);delete this;}}
    bool IsValid()const override{return elements[0]&&!elements[0]->passes.empty();}
    const void* Identity()const override{return this;}
    const NativeWorldMaterialSet::PassRecord& Pass(u32 element)const
    {R_ASSERT(element<6&&elements[element]&&!elements[element]->passes.empty());return *elements[element]->passes.front();}
};
}
struct NativeWorldEffectMaterials::Impl:EffectMaterial::Owner
{
    NativeWorldScene& scene;NativeWorldMaterialLibrary& library;NativeRenderResourcesDX11& core;
    native_world_material::Options options;bool sun;
    std::map<std::string,EffectMaterial*> shaders;
    Impl(NativeWorldScene& s,NativeWorldMaterialLibrary& l,NativeRenderResourcesDX11& c,const native_world_material::Options& o,bool ss)
        :scene(s),library(l),core(c),options(o),sun(ss){}
    void Retiring(EffectMaterial& material)override
    {scene.DrawContext().ForgetMaterialOwner(material.materials.OwnerIdentity());R_ASSERT(shaders.erase(material.canonical)==1);}
    void Prepare(EffectMaterial& material)
    {
        material.AddRef();EffectShaderRef ref(&material);scene.Sprites().Prepare(ref);
    }
};
NativeWorldEffectMaterials::NativeWorldEffectMaterials(NativeWorldScene& s,NativeWorldMaterialLibrary& l,NativeRenderResourcesDX11& c,
    const native_world_material::Options& o,bool sun):impl_(new Impl(s,l,c,o,sun)){}
NativeWorldEffectMaterials::~NativeWorldEffectMaterials(){R_ASSERT2(impl_->shaders.empty(),"World effects outlived the native scene");delete impl_;}
IEffectShader* NativeWorldEffectMaterials::Create(const char* shader,const char* textures,bool prepare_sprite)
{
    R_ASSERT(shader);std::unique_ptr<EffectMaterial> candidate(new EffectMaterial(*impl_,impl_->library,impl_->core,impl_->options,impl_->sun,shader,textures));
    auto found=impl_->shaders.find(candidate->canonical);
    if(found!=impl_->shaders.end()){auto* value=found->second;value->AddRef();value->prepare_sprite|=prepare_sprite;if(prepare_sprite)impl_->Prepare(*value);return value;}
    auto* value=candidate.release();value->prepare_sprite=prepare_sprite;
    impl_->shaders.emplace(value->canonical,value);if(prepare_sprite)impl_->Prepare(*value);return value;
}
void NativeWorldEffectMaterials::PrepareAll(){for(const auto& entry:impl_->shaders)if(entry.second->prepare_sprite)impl_->Prepare(*entry.second);}
const NativeWorldMaterialSet::PassRecord& NativeWorldEffectPass(const EffectShaderRef& ref,u32 element)
{auto* value=dynamic_cast<EffectMaterial*>(ref.get());R_ASSERT(value);return value->Pass(element);}
const NativeWorldMaterialSet::PassRecord& NativeWorldEffectPass(const NativeWallmarkMaterialRef& ref,u32 element)
{auto* value=dynamic_cast<EffectMaterial*>(ref.get());R_ASSERT(value);return value->Pass(element);}
NativeWallmarkMaterialRef NativeWorldWallmarkMaterial(const EffectShaderRef& ref)
{auto* value=dynamic_cast<EffectMaterial*>(ref.get());R_ASSERT(value);value->AddRef();return NativeWallmarkMaterialRef(value);}
const native_model::VisualData& NativeWorldEffectSource(const EffectShaderRef& ref)
{auto* value=dynamic_cast<EffectMaterial*>(ref.get());R_ASSERT(value);return value->source;}
