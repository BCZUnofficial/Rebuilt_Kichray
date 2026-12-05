#ifdef _WIN64
#include "../xrCore/xrCore.h"
#include "EngineLinkage.h"
#else
#include "stdafx.h"
#endif
#include "NativeWorldMaterialScripts.h"
#include "ai_script_space.h"
#include "ai_script_lua_extension.h"
#include "luabind/return_reference_to_policy.hpp"
#include <algorithm>
#include <cstdlib>

namespace nm=native_world_material;
namespace
{
// Fluent methods return the same Lua userdata on both Luabind ABIs.
auto ScriptSelf()
{
#ifdef _WIN64
    return luabind::return_reference_to<1>();
#else
    return luabind::return_reference_to(_1);
#endif
}
struct ScriptContext {nm::Element* element;nm::Pass pass;bool begun=false;};
void Operation(ScriptContext& c,nm::SourceOperation::Kind kind,unsigned sampler=0,unsigned a=0,unsigned b=0,unsigned d=0,const char* texture=nullptr)
{nm::SourceOperation op;op.kind=kind;op.sampler=sampler;op.a=a;op.b=b;op.c=d;if(texture)op.texture=texture;c.pass.source_operations.push_back(op);}
class NativeScriptSampler
{
    ScriptContext* context;std::size_t index;
    nm::Sampler& Get(){return context->pass.samplers[index];}
    NativeScriptSampler& Address(nm::Address value){Get().address=value;Operation(*context,nm::SourceOperation::SamplerAddress,unsigned(index),unsigned(value));return *this;}
    NativeScriptSampler& Filter(nm::SourceOperation::Kind kind,nm::Filter value)
    {if(kind==nm::SourceOperation::SamplerMin)Get().min_filter=value;else if(kind==nm::SourceOperation::SamplerMip)Get().mip_filter=value;else Get().mag_filter=value;Operation(*context,kind,unsigned(index),unsigned(value));return *this;}
    NativeScriptSampler& Filters(nm::Filter min,nm::Filter mip,nm::Filter mag)
    {Filter(nm::SourceOperation::SamplerMin,min);Filter(nm::SourceOperation::SamplerMip,mip);Filter(nm::SourceOperation::SamplerMag,mag);return *this;}
public:
    NativeScriptSampler(ScriptContext* c,std::size_t i):context(c),index(i){}
    NativeScriptSampler(const NativeScriptSampler&)=default;
    NativeScriptSampler& texture(LPCSTR v){Get().texture=v?v:"";Operation(*context,nm::SourceOperation::SamplerTexture,unsigned(index),v!=nullptr,0,0,v);return *this;}
    NativeScriptSampler& project(bool v){Get().projective=v;Operation(*context,nm::SourceOperation::SamplerProjective,unsigned(index),v);return *this;}
    NativeScriptSampler& clamp(){return Address(nm::Address::Clamp);}
    NativeScriptSampler& wrap(){return Address(nm::Address::Wrap);}
    NativeScriptSampler& mirror(){return Address(nm::Address::Mirror);}
    NativeScriptSampler& anisotropic(){return Filters(nm::Filter::Anisotropic,nm::Filter::Linear,nm::Filter::Anisotropic);}
    NativeScriptSampler& trilinear(){return Filters(nm::Filter::Linear,nm::Filter::Linear,nm::Filter::Linear);}
    NativeScriptSampler& bilinear(){return Filters(nm::Filter::Linear,nm::Filter::Point,nm::Filter::Linear);}
    NativeScriptSampler& linear(){return Filters(nm::Filter::Linear,nm::Filter::None,nm::Filter::Linear);}
    NativeScriptSampler& none(){return Filters(nm::Filter::Point,nm::Filter::None,nm::Filter::Point);}
    NativeScriptSampler& min_none(){return Filter(nm::SourceOperation::SamplerMin,nm::Filter::None);}
    NativeScriptSampler& min_point(){return Filter(nm::SourceOperation::SamplerMin,nm::Filter::Point);}
    NativeScriptSampler& min_linear(){return Filter(nm::SourceOperation::SamplerMin,nm::Filter::Linear);}
    NativeScriptSampler& min_aniso(){return Filter(nm::SourceOperation::SamplerMin,nm::Filter::Anisotropic);}
    NativeScriptSampler& mip_none(){return Filter(nm::SourceOperation::SamplerMip,nm::Filter::None);}
    NativeScriptSampler& mip_point(){return Filter(nm::SourceOperation::SamplerMip,nm::Filter::Point);}
    NativeScriptSampler& mip_linear(){return Filter(nm::SourceOperation::SamplerMip,nm::Filter::Linear);}
    NativeScriptSampler& mag_none(){return Filter(nm::SourceOperation::SamplerMag,nm::Filter::None);}
    NativeScriptSampler& mag_point(){return Filter(nm::SourceOperation::SamplerMag,nm::Filter::Point);}
    NativeScriptSampler& mag_linear(){return Filter(nm::SourceOperation::SamplerMag,nm::Filter::Linear);}
};
class NativeScriptCompiler
{
    ScriptContext* context;
public:
    NativeScriptCompiler(ScriptContext* c):context(c){}
    NativeScriptCompiler(const NativeScriptCompiler&)=default;
    NativeScriptCompiler& begin(LPCSTR vs,LPCSTR ps){context->pass=nm::Pass();context->pass.vertex_shader=vs;context->pass.pixel_shader=ps;context->pass.state.fog=true;context->begun=true;Operation(*context,nm::SourceOperation::Begin);return *this;}
    NativeScriptCompiler& sorting(int p,bool strict){VERIFY(!strict||p/2==1);context->element->priority=p;context->element->strict_sorting=strict;return *this;}
    NativeScriptCompiler& emissive(bool v){context->element->emissive=v;return *this;}
    NativeScriptCompiler& distort(bool v){context->element->distortion=v;return *this;}
    NativeScriptCompiler& wmark(bool v){context->element->wallmark=v;return *this;}
    NativeScriptCompiler& fog(bool v){context->pass.state.fog=v;Operation(*context,nm::SourceOperation::LightFog,0,0,v);return *this;}
    NativeScriptCompiler& zb(bool test,bool write){context->pass.state.z_test=test;context->pass.state.z_write=write;Operation(*context,nm::SourceOperation::Depth,0,test,write);return *this;}
    NativeScriptCompiler& blend(bool enable,u32 src,u32 dst){auto& s=context->pass.state;s.blend=enable&&!(src==2&&dst==1);s.blend_source=nm::Blend(s.blend?src:2);s.blend_destination=nm::Blend(s.blend?dst:1);Operation(*context,nm::SourceOperation::BlendMode,0,enable,src,dst);return *this;}
    NativeScriptCompiler& aref(bool enable,u32 ref){context->pass.state.alpha_test=enable;context->pass.state.alpha_ref=enable?std::min<u32>(ref,255):0;Operation(*context,nm::SourceOperation::AlphaTest,0,enable,ref);return *this;}
    NativeScriptSampler sampler(LPCSTR name){nm::Sampler s;s.name=name;if(s.name=="s_base"||s.name=="s_detail")s.min_filter=s.mag_filter=nm::Filter::Anisotropic;const auto i=context->pass.samplers.size();context->pass.samplers.push_back(s);Operation(*context,nm::SourceOperation::SamplerDefaults,unsigned(i));return NativeScriptSampler(context,i);}
};
class NativeScriptBlend{};
std::string Undecorated(const char* shader)
{std::string result=shader?shader:"null";for(auto& c:result)if(c=='\\')c='_';return result;}
void ScriptLog(LPCSTR text){Msg("[R4 material] %s",text);}
void* ScriptAlloc(void*,void* ptr,std::size_t,std::size_t size)
{if(!size){std::free(ptr);return 0;}return std::realloc(ptr,size);}
}
struct NativeWorldMaterialScripts::Impl {lua_State* state=0;};
NativeWorldMaterialScripts::NativeWorldMaterialScripts():impl_(new Impl){}
NativeWorldMaterialScripts::~NativeWorldMaterialScripts(){Unload();delete impl_;}
void NativeWorldMaterialScripts::Unload(){if(impl_->state)lua_close(impl_->state);impl_->state=0;}
bool NativeWorldMaterialScripts::Load(std::string& error)
{
    Unload();error.clear();lua_State* vm=impl_->state=lua_newstate(ScriptAlloc,0);
    if(!vm){error="cannot create native material Lua state";return false;}
#ifdef _WIN64
    // LuaJIT 2 library openers expect the module name at stack index 1.
    const luaL_Reg libraries[] = {{"", luaopen_base}, {LUA_TABLIBNAME, luaopen_table},
        {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math}, {LUA_JITLIBNAME, luaopen_jit}};
    for (const auto& lib : libraries) {
        lua_pushcfunction(vm, lib.func);
        lua_pushstring(vm, lib.name);
        lua_call(vm, 1, 0);
    }
#else
    luaopen_base(vm);luaopen_table(vm);luaopen_string(vm);luaopen_math(vm);
#ifdef USE_JIT
    luaopen_jit(vm);
#endif
#endif
    using namespace luabind;
    luabind::open(vm);
    module(vm)[def("log",ScriptLog)];
    module(vm)[
        class_<NativeScriptSampler>("_sampler")
            .def(constructor<const NativeScriptSampler&>())
            .def("texture",&NativeScriptSampler::texture,ScriptSelf())
            .def("project",&NativeScriptSampler::project,ScriptSelf())
            .def("clamp",&NativeScriptSampler::clamp,ScriptSelf())
            .def("wrap",&NativeScriptSampler::wrap,ScriptSelf())
            .def("mirror",&NativeScriptSampler::mirror,ScriptSelf())
            .def("f_anisotropic",&NativeScriptSampler::anisotropic,ScriptSelf())
            .def("f_trilinear",&NativeScriptSampler::trilinear,ScriptSelf())
            .def("f_bilinear",&NativeScriptSampler::bilinear,ScriptSelf())
            .def("f_linear",&NativeScriptSampler::linear,ScriptSelf())
            .def("f_none",&NativeScriptSampler::none,ScriptSelf())
            .def("fmin_none",&NativeScriptSampler::min_none,ScriptSelf())
            .def("fmin_point",&NativeScriptSampler::min_point,ScriptSelf())
            .def("fmin_linear",&NativeScriptSampler::min_linear,ScriptSelf())
            .def("fmin_aniso",&NativeScriptSampler::min_aniso,ScriptSelf())
            .def("fmip_none",&NativeScriptSampler::mip_none,ScriptSelf())
            .def("fmip_point",&NativeScriptSampler::mip_point,ScriptSelf())
            .def("fmip_linear",&NativeScriptSampler::mip_linear,ScriptSelf())
            .def("fmag_none",&NativeScriptSampler::mag_none,ScriptSelf())
            .def("fmag_point",&NativeScriptSampler::mag_point,ScriptSelf())
            .def("fmag_linear",&NativeScriptSampler::mag_linear,ScriptSelf()),
        class_<NativeScriptCompiler>("_compiler")
            .def(constructor<const NativeScriptCompiler&>())
            .def("begin",&NativeScriptCompiler::begin,ScriptSelf())
            .def("sorting",&NativeScriptCompiler::sorting,ScriptSelf())
            .def("emissive",&NativeScriptCompiler::emissive,ScriptSelf())
            .def("distort",&NativeScriptCompiler::distort,ScriptSelf())
            .def("wmark",&NativeScriptCompiler::wmark,ScriptSelf())
            .def("fog",&NativeScriptCompiler::fog,ScriptSelf())
            .def("zb",&NativeScriptCompiler::zb,ScriptSelf())
            .def("blend",&NativeScriptCompiler::blend,ScriptSelf())
            .def("aref",&NativeScriptCompiler::aref,ScriptSelf())
            .def("sampler",&NativeScriptCompiler::sampler),
        class_<NativeScriptBlend>("blend").enum_("blend")[
            value("zero",1),value("one",2),value("srccolor",3),value("invsrccolor",4),
            value("srcalpha",5),value("invsrcalpha",6),value("destalpha",7),value("invdestalpha",8),
            value("destcolor",9),value("invdestcolor",10),value("srcalphasat",11)]
    ];
    auto* files=FS.file_list_open("$game_shaders$","r2\\",FS_ListFiles|FS_RootOnly);
    if(!files){error="cannot list source material scripts";Unload();return false;}
    bool ok=true;
    for(u32 i=0;i<files->size();++i) {
        std::string name=(*files)[i];const auto dot=name.find_last_of('.');
        if(dot==std::string::npos||name.substr(dot)!=".s")continue;
        const std::string namesp=dot?name.substr(0,dot):"_G";string_path path;
        const std::string relative="r2\\"+name;FS.update_path(path,"$game_shaders$",relative.c_str());
        // Shared source namespace loader is graphics-independent; preserve its
        // global snapshot/restore semantics rather than replacing Lua with a DSL.
        if(!Script::bfLoadFileIntoNamespace(vm,path,namesp.c_str(),true)){error="cannot load native material script: "+name;ok=false;break;}
    }
    FS.file_list_close(files);
    if(!ok){Unload();return false;}
#if defined(USE_JIT) || defined(_WIN64)
    luaJIT_setmode(vm,LUAJIT_MODE_ENGINE,LUAJIT_MODE_ON);
#endif
    return true;
}
bool NativeWorldMaterialScripts::Has(const char* shader)const
{
    if(!impl_->state)return false;const auto name=Undecorated(shader);
    return Script::bfIsObjectPresent(impl_->state,name.c_str(),"normal",LUA_TFUNCTION)||
           Script::bfIsObjectPresent(impl_->state,name.c_str(),"l_special",LUA_TFUNCTION);
}
bool NativeWorldMaterialScripts::Compile(const char* shader,const std::vector<std::string>& textures,
    const nm::TextureLookup& lookup,nm::Material& out,std::string& error)const
{
    out=nm::Material();error.clear();
    if(!Has(shader)||textures.empty()){error="source Lua material/texture is unavailable";return false;}
    const auto name=Undecorated(shader);auto* vm=impl_->state;
    const char* functions[5]={"normal","normal","l_point","l_spot","l_special"};
    nm::TextureInfo detail;
    for(unsigned i=0;i<5;++i) {
        const char* fn=functions[i];bool use_detail=false;
        if(i==0&&Script::bfIsObjectPresent(vm,name.c_str(),"normal_hq",LUA_TFUNCTION)) {
            detail=lookup.Describe(textures[0]);use_detail=!detail.detail.empty();fn=use_detail?"normal_hq":"normal";
        } else {
            if(!Script::bfIsObjectPresent(vm,name.c_str(),fn,LUA_TFUNCTION))continue;
            if(i<2){detail=lookup.Describe(textures[0]);use_detail=!detail.detail.empty();}
        }
        if(!Script::bfIsObjectPresent(vm,name.c_str(),fn,LUA_TFUNCTION)){error="missing source Lua material function: "+name+"."+fn;return false;}
        ScriptContext c;c.element=&out.elements[i];if(use_detail){c.element->detail_scale=detail.detail_scale;c.element->detail_identity=textures[0];}
        luabind::object table=luabind::get_globals(vm)[name.c_str()];
        luabind::functor<void> function=luabind::object_cast<luabind::functor<void>>(table[fn]);
        NativeScriptCompiler compiler(&c);
        const char* second=textures.size()>1?textures[1].c_str():"null";
        function(compiler,textures[0].c_str(),second,detail.detail.empty()?"null":detail.detail.c_str());
        if(!c.begun){error="source material function omitted begin: "+name;return false;}
        c.element->passes.push_back(c.pass);
    }
    return true;
}
