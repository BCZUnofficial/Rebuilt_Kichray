#include "stdafx.h"
#include "NativeWorldMaterialLibrary.h"
#include "NativeResourceDataDX11.h"
#include "NativeWorldMaterialScripts.h"
#include "ETextureParams.h"
#include <map>
#include <vector>

namespace nm=native_world_material;
namespace nr=native_resource_data;
struct NativeWorldMaterialLibrary::Impl
{
    struct Metadata {nm::TextureInfo info;bool has_association=false,has_specification=false;};
    std::map<std::string,Metadata> textures;
    std::map<std::string,std::vector<unsigned char>> blenders;
    NativeWorldMaterialScripts scripts;
};
NativeWorldMaterialLibrary::NativeWorldMaterialLibrary():impl_(new Impl){}
NativeWorldMaterialLibrary::~NativeWorldMaterialLibrary(){delete impl_;}
void NativeWorldMaterialLibrary::Unload(){impl_->scripts.Unload();impl_->textures.clear();impl_->blenders.clear();}
namespace
{
std::string ThmName(std::string name)
{
    const auto p=name.find_last_of('.');
    if(p!=std::string::npos) {
        const auto ext=nr::Lower(name.substr(p));
        if(ext==".tga"||ext==".thm"||ext==".dds"||ext==".bmp"||ext==".ogm")name.resize(p);
    }
    return name;
}
}
bool NativeWorldMaterialLibrary::Load(std::string& error)
{
    Unload();error.clear();
    string_path path;FS.update_path(path,"$game_textures$","textures.ltx");
    if(FS.exist(path)) {
        CInifile ini(path);
        if(ini.section_exist("association")) {
            const CInifile::Sect& section=ini.r_section("association");
            for(auto it=section.Data.begin();it!=section.Data.end();++it) {
                auto& data=impl_->textures[it->first.c_str()];
                char name[260];float scale;
                if(std::sscanf(it->second.c_str(),"%259[^,],%f",name,&scale)!=2){error="invalid source texture association";Unload();return false;}
                data.has_association=true;data.info.detail=name;data.info.detail_scale=scale;
                const char* value=it->second.c_str();
                data.info.detail_diffuse=false;data.info.detail_bump=false;
                if(strstr(value,"usage[diffuse_or_bump]")){data.info.detail_diffuse=true;data.info.detail_bump=true;}
                else if(strstr(value,"usage[bump]"))data.info.detail_bump=true;
                else if(strstr(value,"usage[diffuse]"))data.info.detail_diffuse=true;
            }
        }
        if(ini.section_exist("specification")) {
            const CInifile::Sect& section=ini.r_section("specification");
            for(auto it=section.Data.begin();it!=section.Data.end();++it) {
                auto& data=impl_->textures[it->first.c_str()];char mode[260];float material;
                if(std::sscanf(it->second.c_str(),"bump_mode[%259[^]]], material[%f]",mode,&material)!=2){error="invalid source texture specification";Unload();return false;}
                data.has_specification=true;data.info.material=material;
                data.info.bump=std::strncmp(mode,"use:",4)==0?mode+4:"";
            }
        }
    }
    // Preserve the source's LTX -> THM precedence, including its fmt comparison
    // against ETType constants (do not silently change it to tp.type).
    FS_FileSet files;FS.file_list(files,"$game_textures$",FS_ListFiles,"*.thm");
    for(auto it=files.begin();it!=files.end();++it) {
        IReader* reader=FS.r_open("$game_textures$",it->name.c_str());
        if(!reader){error="missing native texture metadata: "+std::string(it->name.c_str());Unload();return false;}
        if(!reader->find_chunk(THM_CHUNK_TYPE)){FS.r_close(reader);error="missing source THM type chunk";Unload();return false;}
        reader->r_u32();STextureParams tp;tp.Load(*reader);FS.r_close(reader);
        if(tp.fmt==STextureParams::ttImage||tp.fmt==STextureParams::ttTerrain||tp.fmt==STextureParams::ttNormalMap) {
            auto& data=impl_->textures[ThmName(it->name.c_str())];
            if(tp.detail_name.size()&&tp.flags.is_any(STextureParams::flDiffuseDetail|STextureParams::flBumpDetail)) {
                data.has_association=true;data.info.detail=tp.detail_name.c_str();data.info.detail_scale=tp.detail_scale;
                data.info.detail_diffuse=tp.flags.is(STextureParams::flDiffuseDetail)!=0;
                data.info.detail_bump=tp.flags.is(STextureParams::flBumpDetail)!=0;
            }
            data.has_specification=true;data.info.material=tp.material+tp.material_weight;
            data.info.bump=tp.bump_mode==STextureParams::tbmUse?tp.bump_name.c_str():"";
        }
    }
    IReader* library=FS.r_open("$game_data$","shaders.xr");
    if(!library){error="missing source shader library";Unload();return false;}
    IReader* entries=library->open_chunk(2);
    if(!entries){FS.r_close(library);error="missing source blender library chunk";Unload();return false;}
    for(u32 i=0;;++i) {
        IReader* entry=entries->open_chunk(i);if(!entry)break;
        nr::Material desc;
        const auto* bytes=static_cast<const unsigned char*>(entry->pointer());
        if(!nr::ParseMaterial(bytes,entry->length(),desc,error)){entry->close();entries->close();FS.r_close(library);Unload();return false;}
        impl_->blenders[desc.name]=std::vector<unsigned char>(bytes,bytes+entry->length());entry->close();
    }
    entries->close();FS.r_close(library);
    if(!impl_->scripts.Load(error)){Unload();return false;}
    return true;
}
nm::TextureInfo NativeWorldMaterialLibrary::Describe(const std::string& name)const
{
    const auto it=impl_->textures.find(name);return it==impl_->textures.end()?nm::TextureInfo():it->second.info;
}
bool NativeWorldMaterialLibrary::HasScript(const char* name)const
{return impl_->scripts.Has(name);}
bool NativeWorldMaterialLibrary::Compile(const char* shader,const char* textures,const nm::Options& options,nm::Material& out,std::string& error)const
{
    const std::string name=shader?shader:"null";
    if(HasScript(shader))return impl_->scripts.Compile(shader,nr::TextureList(textures),*this,out,error);
    const auto it=impl_->blenders.find(name);
    if(it==impl_->blenders.end()){error="unknown source world material: "+name;return false;}
    nm::Description desc;
    if(!nm::DecodeDescription(it->second.data(),it->second.size(),desc,error))return false;
    const auto list=nr::TextureList(textures);
    return nm::Compile(desc,list,*this,options,out,error);
}
std::size_t NativeWorldMaterialLibrary::TextureDescriptionCount()const{return impl_->textures.size();}
std::size_t NativeWorldMaterialLibrary::BlenderCount()const{return impl_->blenders.size();}
