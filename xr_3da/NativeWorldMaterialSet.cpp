#include "stdafx.h"
#include "NativeWorldMaterialSet.h"
#include "NativeWorldMaterialLibrary.h"
#include "NativeWorldSourcePrograms.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeVisual.h"
#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <tuple>
#include <atomic>

namespace nm = native_world_material;
namespace ns = native_scene;
namespace source = native_world_source;
namespace
{
void Number(std::string& key,std::uint64_t n)
{ for(unsigned i=0;i<8;++i)key.push_back(char(n>>(i*8))); }
void String(std::string& key,const std::string& s)
{ Number(key,s.size());key+=s; }
std::string Lower(std::string s)
{ for(auto& c:s)if(c>='A'&&c<='Z')c=char(c-'A'+'a');return s; }
std::string TextureName(std::string s)
{
    const auto dot=s.find_last_of('.');
    if(dot!=std::string::npos){const auto ext=Lower(s.substr(dot));
        if(ext==".dds"||ext==".tga"||ext==".bmp"||ext==".ogm")s.resize(dot);}
    return s;
}
using Groups=std::array<std::uint64_t,5>;
native_water::Profile WaterProfile(std::string name)
{
    using Profile = native_water::Profile;
    name = Lower(name);
    std::replace(name.begin(), name.end(), '/', '\\');
    if (name == "water\\water_water") return Profile::Clear;
    if (name == "water\\water_studen") return Profile::Studen;
    if (name == "water\\water_ryaska1" || name == "water\\water_ryska") return Profile::Duckweed;
    return Profile::Generic;
}
Groups GroupKey(const ns::GroupIdentity& g)
{return {{g.vertex_shader,g.pixel_shader,g.constants,g.state,g.texture_list}};}
struct Identities
{
    std::map<std::string,std::uint64_t> values;
    std::uint64_t Intern(const std::string& key)
    { auto i=values.find(key);if(i!=values.end())return i->second;
      const auto id=std::uint64_t(values.size())+1;values.emplace(key,id);return id; }
    std::string Key(std::uint64_t id)const
    {if(!id)return {};for(const auto& value:values)if(value.second==id)return value.first;R_ASSERT(false);return {};}
};
std::atomic<std::uint64_t> next_material_owner(1);
struct Constant
{
    std::uint16_t type=0,destination=0;
    std::uint16_t ps_index=65535,ps_class=65535,vs_index=65535,vs_class=65535,samp_index=65535,samp_class=65535;
};
using Constants=std::map<std::string,Constant>;
// The source filesystem is case-insensitive; its logical shader resource keys
// are not. Normalize only this lookup, never the group identity below.
const source::Program* Program(const std::string& name,bool pixel,bool sun,int skin)
{ return source::Find((Lower(name)+(pixel?".ps":".vs")).c_str(),sun,pixel?-1:skin); }
bool Merge(Constants& table,const source::Program* program,bool pixel,std::string& error)
{
    if(!program)return true;
    for(unsigned i=0;i<program->count;++i)
    {
        const auto& in=program->constants[i];Constant c;
        c.type=in.set==0?2:in.set==1?1:0;
        c.destination=pixel?1:2;
        std::uint16_t cls=65535;
        if(in.kind==0)cls=0;
        else if(in.kind==1)cls=1;
        else if(in.kind==2&&in.columns==4&&in.rows==3&&(in.count==2||in.count==3))cls=in.count;
        else if(in.kind==2&&in.columns==4&&in.rows==4&&in.count==4)cls=4;
        else if(in.kind==4&&in.type>=10&&in.type<=14)
        { c.type=99;c.destination=4;c.samp_index=std::uint16_t(in.index+(pixel?0:257));c.samp_class=99; }
        else {error="unsupported source constant class: "+std::string(program->file)+":"+in.name;return false;}
        if(c.destination!=4)
        {if(pixel){c.ps_index=in.index;c.ps_class=cls;}else{c.vs_index=in.index;c.vs_class=cls;}}
        const auto found=table.find(in.name);
        if(found==table.end())table.emplace(in.name,c);
        else
        {
            auto& d=found->second;
            if(d.type!=c.type){error="source constant type mismatch: "+std::string(in.name);return false;}
            d.destination|=c.destination;
            if(c.destination&4){d.samp_index=c.samp_index;d.samp_class=c.samp_class;}
            else if(pixel){d.ps_index=c.ps_index;d.ps_class=c.ps_class;}
            else{d.vs_index=c.vs_index;d.vs_class=c.vs_class;}
        }
    }
    return true;
}
std::string ConstantKey(const Constants& table,const nm::Element& element)
{
    std::string result;
    for(const auto& v:table)
    {
        String(result,v.first);const auto& c=v.second;
        Number(result,c.type);Number(result,c.destination);
        Number(result,c.ps_index);Number(result,c.ps_class);Number(result,c.vs_index);Number(result,c.vs_class);
        Number(result,c.samp_index);Number(result,c.samp_class);
        // All other registered handlers are global functions of the constant's
        // name. dt_params alone carries a per-base-texture scaler identity.
        String(result,v.first=="dt_params"?element.detail_identity:std::string());
    }
    return result;
}
struct StateEntry {std::uint32_t kind,stage,name,value;};
struct States
{
    std::vector<StateEntry> values;
    void Set(std::uint32_t kind,std::uint32_t stage,std::uint32_t name,std::uint32_t value)
    {
        for(auto i=values.begin();i!=values.end();++i)
            if(i->kind==kind&&i->stage==stage&&i->name==name){values.erase(i);break;}
        values.push_back({kind,stage,name,value});
    }
    void RS(std::uint32_t name,std::uint32_t value){Set(0,0,name,value);}
    void TSS(std::uint32_t stage,std::uint32_t name,std::uint32_t value){Set(1,stage,name,value);}
    void SAMP(std::uint32_t stage,std::uint32_t name,std::uint32_t value){Set(2,stage,name,value);}
    void Equation(unsigned stage,bool alpha,unsigned first,unsigned op,unsigned second)
    {TSS(stage,alpha?4:1,op);if(op!=1){if(op!=3)TSS(stage,alpha?5:2,first);if(op!=2)TSS(stage,alpha?6:3,second);}}
    std::string Key()const
    {std::string s;for(const auto& v:values){Number(s,v.kind);Number(s,v.stage);Number(s,v.name);Number(s,v.value);}return s;}
};
void InitialState(States& out,const nm::Pass& pass,unsigned index)
{
    const auto& s=pass.state;
    out.RS(23,s.z_test?4:8);out.RS(14,s.z_write&&index==0);
    const bool blend=s.blend&&!(s.blend_source==nm::Blend::One&&s.blend_destination==nm::Blend::Zero);
    out.RS(27,blend);out.RS(19,blend?unsigned(s.blend_source):2);out.RS(20,blend?unsigned(s.blend_destination):1);
    out.RS(15,s.alpha_test);if(s.alpha_test)out.RS(24,(std::min)(s.alpha_ref,255u));
    out.RS(137,s.lighting);out.RS(28,s.fog);
    if(pass.screen==nm::Pass::ScreenEquation::None&&Lower(pass.pixel_shader)=="null")
    {out.TSS(0,1,1);out.TSS(0,4,1);}
}
void RecordSamplerState(States& out,const nm::Pass& pass,const nm::Sampler& sampler,unsigned stage)
{
    const bool screen=pass.screen!=nm::Pass::ScreenEquation::None;
    if(screen)
    {
        // StageBegin's default is overwritten and moved by StageSET_Address.
        out.SAMP(stage,1,1);out.SAMP(stage,2,1);
        out.SAMP(stage,1,unsigned(sampler.address));out.SAMP(stage,2,unsigned(sampler.address));
        if(pass.screen==nm::Pass::ScreenEquation::Wallmark)
        {out.Equation(stage,false,stage?0:2,stage?12:2,stage?1:0);out.Equation(stage,true,stage?0:2,stage?4:2,stage?1:0);}
        else
        {const unsigned op=pass.screen==nm::Pass::ScreenEquation::Modulate2X?5:pass.screen==nm::Pass::ScreenEquation::Modulate4X?6:4;
         out.Equation(stage,false,2,op,0);out.Equation(stage,true,2,op==4?4:2,0);}
    }
    else
    {out.SAMP(stage,1,unsigned(sampler.address));out.SAMP(stage,2,unsigned(sampler.address));out.SAMP(stage,3,unsigned(sampler.address));}
    auto min=sampler.min_filter,mag=sampler.mag_filter;
    if(!screen&&(sampler.name=="s_base"||sampler.name=="s_detail")&&min==nm::Filter::Linear)
    {min=mag=nm::Filter::Anisotropic;}
    out.SAMP(stage,6,unsigned(min));out.SAMP(stage,7,unsigned(sampler.mip_filter));out.SAMP(stage,5,unsigned(mag));
    if(!screen&&stage<4)out.TSS(stage,24,sampler.projective?256:0);
}
int NativeSlot(const std::string& name)
{
    if(name=="s_nmap")return 1; // Water uses the source normal map, not s_bump.
    if(name=="s_env0")return 2;
    if(name=="s_env1")return 3;
    if(name=="s_env")return 1; // Forward environment families do not use s_bump.
    if(name=="s_distort"||name=="s_another")return 1; // Source particle/model distortion aliases.
    static const char* names[]={"s_base","s_bump","s_bumpX","s_detail","s_bumpD","s_hemi","s_mask","s_dt_r","s_dt_g","s_dt_b","s_dt_a","s_dn_r","s_dn_g","s_dn_b","s_dn_a","s_lmap"};
    for(int i=0;i<16;++i)if(name==names[i])return i;return -1;
}
void FinalState(const States& states,const Constants& constants,const nm::Pass& pass,NativeWorldMaterialSet::PassRecord& record)
{
    auto& out=record.state;
    for(const auto& value:states.values)if(value.kind==0)
    {
        switch(value.name)
        {
        case 23:out.z_test=value.value!=8;break;case 14:out.z_write=value.value!=0;break;
        case 27:out.blend=value.value!=0;break;case 19:out.blend_source=nm::Blend(value.value);break;
        case 20:out.blend_destination=nm::Blend(value.value);break;
        case 15:out.alpha_test=value.value!=0;break;case 24:out.alpha_ref=value.value;break;
        case 137:out.lighting=value.value!=0;break;case 28:out.fog=value.value!=0;break;
        }
    }
    auto sampler=[&](unsigned slot,unsigned stage)
    {
        auto& out=record.sampler_states[slot];
        for(const auto& value:states.values)if(value.stage==stage)
        {
            if(value.kind==1&&value.name==24){out.projective=(value.value&256)!=0;out.written_fields|=64;}
            if(value.kind!=2)continue;
            switch(value.name)
            {
            case 1:out.address_u=nm::Address(value.value);out.written_fields|=1;break;
            case 2:out.address_v=nm::Address(value.value);out.written_fields|=2;break;
            case 3:out.address_w=nm::Address(value.value);out.written_fields|=4;break;
            case 6:out.min_filter=nm::Filter(value.value);out.written_fields|=8;break;
            case 7:out.mip_filter=nm::Filter(value.value);out.written_fields|=16;break;
            case 5:out.mag_filter=nm::Filter(value.value);out.written_fields|=32;break;
            }
        }
    };
    for(const auto& constant:constants)
    {const int slot=NativeSlot(constant.first);if(slot>=0&&constant.second.type==99)sampler(unsigned(slot),constant.second.samp_index);}
    if(pass.screen!=nm::Pass::ScreenEquation::None)sampler(0,0);
}
struct MaterialKey
{std::string shader,textures;int skin;};
struct MaterialView
{const std::string& shader;const std::string& textures;int skin;};
struct MaterialLess
{
    using is_transparent=void;
    template<class A,class B>bool operator()(const A& a,const B& b)const
    {return std::tie(a.shader,a.textures,a.skin)<std::tie(b.shader,b.textures,b.skin);}
};
}

struct NativeWorldMaterialSet::Impl
{
    struct Compiled {nm::Material recipe;std::array<const ElementRecord*,6> elements={{}};bool ready=false;std::string error;};
    struct TextureList {std::vector<ns::TextureRank> ranks;std::vector<NativeTextureDX11*> retained;};
    NativeWorldMaterialLibrary& library;NativeRenderResourcesDX11& core;nm::Options options;bool sun;
    std::string diagnostic;
    const std::uint64_t owner_identity=next_material_owner.fetch_add(1);
    Identities vs_ids,ps_ids,constant_ids,state_ids,texture_ids;
    std::map<MaterialKey,std::unique_ptr<Compiled>,MaterialLess> materials;
    std::vector<const Compiled*> level;
    std::map<Groups,std::unique_ptr<PassRecord>> passes;
    std::map<std::string,std::unique_ptr<ElementRecord>> elements;
    std::vector<const ElementRecord*> element_ids;
    std::map<std::uint64_t,TextureList> texture_lists;
    Impl(NativeWorldMaterialLibrary& l,NativeRenderResourcesDX11& c,const nm::Options& o,bool s):library(l),core(c),options(o),sun(s){}
    ~Impl(){Clear();}
    void Clear()
    {
        level.clear();elements.clear();element_ids.clear();passes.clear();materials.clear();
        for(auto& list:texture_lists)for(auto*& texture:list.second.retained)core.ReleaseTexture(texture);
        texture_lists.clear();vs_ids.values.clear();ps_ids.values.clear();constant_ids.values.clear();
        state_ids.values.clear();texture_ids.values.clear();diagnostic.clear();
    }
    std::uint64_t TextureIdentity(const std::vector<ActiveSampler>& active)
    {
        std::vector<ns::TextureRank> ranks;
        for(const auto& s:active)ranks.push_back({s.source_stage,std::uint64_t(reinterpret_cast<std::uintptr_t>(s.texture))});
        // ResourceManager_Resources.cpp cmp_tl compares ONLY the stage. Keep
        // duplicates and use the same std::sort, including equal-stage ties.
        std::sort(ranks.begin(),ranks.end(),[](const ns::TextureRank& a,const ns::TextureRank& b){return a.stage<b.stage;});
        std::string key;for(const auto& r:ranks){Number(key,r.stage);Number(key,r.resource);}
        const auto id=texture_ids.Intern(key);
        if(texture_lists.find(id)==texture_lists.end())
        {
            TextureList list;list.ranks=std::move(ranks);
            for(const auto& s:active){core.RetainTexture(s.texture);list.retained.push_back(s.texture);}
            texture_lists.emplace(id,std::move(list));
        }
        return id;
    }
    const PassRecord* Pass(const nm::Element& element,unsigned index,int skin)
    {
        const auto& p=element.passes[index];Constants constants;
        const source::Program* pixel=nullptr;const source::Program* vertex=nullptr;
        if(Lower(p.pixel_shader)!="null")pixel=Program(p.pixel_shader,true,sun,skin);
        if(Lower(p.vertex_shader)!="null")vertex=Program(p.vertex_shader,false,sun,skin);
        if((!pixel&&Lower(p.pixel_shader)!="null")||(!vertex&&Lower(p.vertex_shader)!="null"))
        {diagnostic="missing source shader metadata: "+p.vertex_shader+"/"+p.pixel_shader;return nullptr;}
        if(!Merge(constants,pixel,true,diagnostic)||!Merge(constants,vertex,false,diagnostic))return nullptr;
        std::unique_ptr<PassRecord> record(new PassRecord{});
        record->owner_identity=owner_identity;
        record->recipe=&element;record->pass=index;record->skin=skin;record->static_sun=sun;
        record->detail_used=constants.find("dt_params")!=constants.end()&&!element.detail_identity.empty();
        record->has_base_sampler=constants.find("s_base")!=constants.end();record->base_texture_material=1.f;
        std::string vertex_key=p.vertex_shader;if(skin>=0)vertex_key+="_"+std::to_string(skin);
        record->groups.vertex_shader=vs_ids.Intern(vertex_key);
        record->groups.pixel_shader=ps_ids.Intern(p.pixel_shader);
        record->groups.constants=constants.empty()?0:constant_ids.Intern(ConstantKey(constants,element));
        States states;if(p.source_operations.empty())InitialState(states,p,index);
        // Temporary acquisition references are released whether this pass/list
        // is new or already interned. Only canonical texture lists retain them.
        struct Acquired
        {NativeRenderResourcesDX11& core;std::vector<NativeTextureDX11*> refs;
         ~Acquired(){for(auto*& t:refs)core.ReleaseTexture(t);}} acquired{core,{}};
        struct TextureProperties { float material; native_water::Profile water; };
        std::map<NativeTextureDX11*,TextureProperties> material_values;
        const bool waterColor = p.vertex_shader == "water" && p.pixel_shader == "water";
        auto stage_for=[&](unsigned i)->unsigned
        {
            const auto& sampler=p.samplers[i];if(p.screen!=nm::Pass::ScreenEquation::None)return i;
            const auto constant=constants.find(TextureName(sampler.name));
            if(constant==constants.end())return UINT32_MAX;
            if(constant->second.type!=99){diagnostic="source sampler is not sampler: "+sampler.name;return UINT32_MAX;}
            return constant->second.samp_index;
        };
        auto texture=[&](unsigned i,unsigned stage,const std::string& name)->bool
        {
            if(name.empty()){diagnostic="empty active source texture: "+p.samplers[i].name;return false;}
            auto* texture=core.AcquireTexture(name.c_str());acquired.refs.push_back(texture);
            record->samplers.push_back({p.samplers[i].name,stage,texture});
            const auto baseName = TextureName(name);
            const auto profile = waterColor ? WaterProfile(baseName) : native_water::Profile::Generic;
            material_values.emplace(texture, TextureProperties{library.Describe(baseName).material, profile});
            return true;
        };
        if(p.source_operations.empty())
        {
            for(unsigned i=0;i<p.samplers.size();++i)
            {
                const unsigned stage=stage_for(i);if(!diagnostic.empty())return nullptr;if(stage==UINT32_MAX)continue;
                if(!texture(i,stage,p.samplers[i].texture))return nullptr;
                RecordSamplerState(states,p,p.samplers[i],stage);
            }
        }
        else for(const auto& op:p.source_operations)
        {
            using Op=nm::SourceOperation;
            switch(op.kind)
            {
            case Op::Begin: {
                nm::Pass initial;initial.vertex_shader=p.vertex_shader;initial.pixel_shader=p.pixel_shader;
                initial.state.fog=true;InitialState(states,initial,index);break;}
            case Op::Depth:states.RS(23,op.a?4:8);states.RS(14,op.b&&index==0);break;
            case Op::BlendMode: {
                const bool enable=op.a&&!(op.b==2&&op.c==1);
                states.RS(27,enable);states.RS(19,enable?op.b:2);states.RS(20,enable?op.c:1);break;}
            case Op::AlphaTest:states.RS(15,op.a);if(op.a)states.RS(24,(std::min)(op.b,255u));break;
            case Op::LightFog:states.RS(137,op.a);states.RS(28,op.b);break;
            default: {
                if(op.sampler>=p.samplers.size()){diagnostic="source sampler operation index is outside recipe";return nullptr;}
                const unsigned stage=stage_for(op.sampler);if(!diagnostic.empty())return nullptr;if(stage==UINT32_MAX)break;
                switch(op.kind)
                {
                case Op::SamplerDefaults: {nm::Sampler defaults;defaults.name=p.samplers[op.sampler].name;RecordSamplerState(states,p,defaults,stage);break;}
                case Op::SamplerTexture:if(op.a&&!texture(op.sampler,stage,op.texture))return nullptr;break;
                case Op::SamplerAddress:states.SAMP(stage,1,op.a);states.SAMP(stage,2,op.a);states.SAMP(stage,3,op.a);break;
                // adopt_sampler::_projective calls i_Projective even at stage>=4.
                case Op::SamplerProjective:states.TSS(stage,24,op.a?256:0);break;
                case Op::SamplerMin:states.SAMP(stage,6,op.a);break;
                case Op::SamplerMip:states.SAMP(stage,7,op.a);break;
                case Op::SamplerMag:states.SAMP(stage,5,op.a);break;
                default:break;
                }break;
            }
            }
        }
        if(p.screen!=nm::Pass::ScreenEquation::None)
        {states.TSS(unsigned(p.samplers.size()),1,1);states.TSS(unsigned(p.samplers.size()),4,1);}
        // The source applies the sorted texture list, so the last duplicate
        // stage in that exact list supplies the texture used by each sampler.
        auto bindings=record->samplers;
        std::sort(bindings.begin(),bindings.end(),[](const ActiveSampler& a,const ActiveSampler& b){return a.source_stage<b.source_stage;});
        for(const auto& constant:constants)
        {
            const int slot=NativeSlot(constant.first);if(slot<0||constant.second.type!=99)continue;
            for(const auto& binding:bindings)if(binding.source_stage==constant.second.samp_index)
            {
                record->textures[slot]=binding.texture;
                if (constant.first == "s_base") {
                    const auto& properties = material_values.at(binding.texture);
                    record->base_texture_material = properties.material;
                    record->water_profile = properties.water;
                }
            }
        }
        if(p.screen!=nm::Pass::ScreenEquation::None)
            for(const auto& binding:bindings)if(binding.source_stage==0)record->textures[0]=binding.texture;
        FinalState(states,constants,p,*record);
        record->groups.state=state_ids.Intern(states.Key());
        record->groups.texture_list=TextureIdentity(record->samplers);
        const auto key=GroupKey(record->groups);const auto found=passes.find(key);
        if(found!=passes.end())return found->second.get();
        const auto* result=record.get();passes.emplace(key,std::move(record));return result;
    }
    const ElementRecord* Element(const nm::Element& recipe,int skin)
    {
        if(recipe.passes.empty())return nullptr;
        std::unique_ptr<ElementRecord> record(new ElementRecord{});record->recipe=&recipe;
        std::string key;Number(key,recipe.priority);Number(key,recipe.strict_sorting);Number(key,recipe.emissive);
        Number(key,recipe.wallmark);Number(key,recipe.distortion);Number(key,recipe.passes.size());
        for(unsigned i=0;i<recipe.passes.size();++i)
        {const auto* pass=Pass(recipe,i,skin);if(!pass)return nullptr;record->passes.push_back(pass);for(auto id:GroupKey(pass->groups))Number(key,id);}
        const auto found=elements.find(key);if(found!=elements.end())return found->second.get();
        record->element={ns::ElementId(element_ids.size()),recipe.priority,recipe.strict_sorting,recipe.distortion,
                         recipe.emissive,recipe.wallmark,record->passes.front()->groups};
        const auto* result=record.get();elements.emplace(key,std::move(record));element_ids.push_back(result);return result;
    }
    const Compiled* Compile(const MaterialView& key)
    {
        const auto found=materials.find(key);if(found!=materials.end()){if(!found->second->ready){diagnostic=found->second->error;return nullptr;}return found->second.get();}
        std::unique_ptr<Compiled> value(new Compiled);
        if(!library.Compile(key.shader.c_str(),key.textures.c_str(),options,value->recipe,diagnostic))return nullptr;
        // Keep recipes alive even on a failed later element: already interned
        // passes may refer to earlier elements of this same material.
        auto* result=value.get();materials.emplace(MaterialKey{key.shader,key.textures,key.skin},std::move(value));
        for(unsigned i=0;i<6;++i)
        {result->elements[i]=Element(result->recipe.elements[i],key.skin);
         if(!result->elements[i]&&!result->recipe.elements[i].passes.empty()){result->error=diagnostic;return nullptr;}}
        result->ready=true;return result;
    }
    const Compiled* Resolve(const native_model::VisualData& data)
    {
        if(data.texture_override)
        {
            const int skin=(data.type==4||data.type==5)?int(data.skin.mode):-1;
            return Compile({data.shader,data.texture,skin});
        }
        if(data.material_id==0)return nullptr;
        if(data.material_id>=level.size()){diagnostic="source visual material ID is outside level table";return nullptr;}
        return level[data.material_id];
    }
};
NativeWorldMaterialSet::NativeWorldMaterialSet(NativeWorldMaterialLibrary& l,NativeRenderResourcesDX11& c,const nm::Options& o,bool sun)
    :impl_(new Impl(l,c,o,sun)){}
NativeWorldMaterialSet::~NativeWorldMaterialSet(){delete impl_;}
bool NativeWorldMaterialSet::LoadLevel(const std::vector<native_model::MaterialName>& names,std::string& error)
{
    impl_->diagnostic.clear();std::vector<const Impl::Compiled*> level;
    for(const auto& name:names)
    {
        if(name.encoded.empty()&&name.shader.empty()){level.push_back(nullptr);continue;}
        const auto* material=impl_->Compile({name.shader,name.textures,-1});
        if(!material){error=impl_->diagnostic;return false;}level.push_back(material);
    }
    impl_->level.swap(level);error.clear();return true;
}
bool NativeWorldMaterialSet::Prepare(const native_model::VisualData& data,std::string& error)
{impl_->diagnostic.clear();impl_->Resolve(data);error=impl_->diagnostic;return error.empty();}
std::uint64_t NativeWorldMaterialSet::OwnerIdentity()const{return impl_->owner_identity;}
std::string NativeWorldMaterialSet::CanonicalKey(const native_model::VisualData& data)
{
    impl_->diagnostic.clear();const auto* material=impl_->Resolve(data);R_ASSERT2(material,impl_->diagnostic.c_str());
    std::string key;
    // Literal Shader::equal compares E[0]..E[4], even though creation builds
    // all six. E[5] therefore comes from the first interned owner. Names and
    // local numeric ranks do not participate in the source equality.
    for(u32 slot=0;slot<5;++slot){const auto* element=material->elements[slot];
        Number(key,element!=nullptr);if(!element)continue;
        const auto& r=*element->recipe;Number(key,r.priority);Number(key,r.strict_sorting);
        Number(key,r.emissive);Number(key,r.wallmark);Number(key,r.distortion);Number(key,element->passes.size());
        for(const auto* pass:element->passes){const auto& g=pass->groups;
            String(key,impl_->vs_ids.Key(g.vertex_shader));String(key,impl_->ps_ids.Key(g.pixel_shader));
            String(key,impl_->constant_ids.Key(g.constants));String(key,impl_->state_ids.Key(g.state));
            String(key,impl_->texture_ids.Key(g.texture_list));}
    }
    return key;
}
const ns::Element* NativeWorldMaterialSet::Lookup(IRender_Visual& visual,u32 slot)
{const auto* owner=NativeVisualData(&visual);R_ASSERT2(owner,"native material lookup requires a native visual");return Lookup(owner->Data(),slot);}
const ns::Element* NativeWorldMaterialSet::Lookup(const native_model::VisualData& data,u32 slot)
{
    impl_->diagnostic.clear();
    if(slot>=6){impl_->diagnostic="source element index is outside six slots";return nullptr;}
    const auto* material=impl_->Resolve(data);if(!material||!material->elements[slot])return nullptr;
    return &material->elements[slot]->element;
}
const NativeWorldMaterialSet::ElementRecord* NativeWorldMaterialSet::ElementRecordById(ns::ElementId id)const
{return id<impl_->element_ids.size()?impl_->element_ids[id]:nullptr;}
const NativeWorldMaterialSet::PassRecord* NativeWorldMaterialSet::PassForGroups(const ns::GroupIdentity& groups)const
{const auto i=impl_->passes.find(GroupKey(groups));return i==impl_->passes.end()?nullptr:i->second.get();}
ns::Span<ns::TextureRank> NativeWorldMaterialSet::Textures(std::uint64_t id)const
{const auto i=impl_->texture_lists.find(id);if(i==impl_->texture_lists.end())return {nullptr,0};return {i->second.ranks.data(),i->second.ranks.size()};}
void NativeWorldMaterialSet::Clear(){impl_->Clear();}
const char* NativeWorldMaterialSet::LastDiagnostic()const{return impl_->diagnostic.c_str();}
