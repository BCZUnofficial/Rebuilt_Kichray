#include "stdafx.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeShaderCacheDX11.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

namespace
{
namespace cache = native_shader_cache;

bool CacheOption(const char* option)
{
    const size_t length=std::strlen(option);
    for(const char* p=Core.Params; (p=std::strstr(p,option))!=nullptr; p+=length)
        if((p==Core.Params || p[-1]==' ' || p[-1]=='\t') &&
            (!p[length] || p[length]==' ' || p[length]=='\t'))return true;
    return false;
}

bool KnownFamily(const char* name)
{
    if(!name)return false;
    const std::string requested(name);
    const char* names[]={"world","lighting","combine","menu","ui","environment","postprocess"};
    for(const char* value:names)if(requested==value)return true;
    return false;
}

// Normalize a name inside one namespace. Parent traversal may remove a local
// directory, but cannot remove the family/shared root or address another drive.
bool Normalize(const std::string& input,std::string& output)
{
    output.clear();
    if(input.empty()||input.size()>=MAX_PATH||input[0]=='/'||input[0]=='\\')return false;
    if(input.find(':')!=std::string::npos||input.find('\0')!=std::string::npos)return false;
    std::vector<std::string> segments;std::string text=input;
    std::replace(text.begin(),text.end(),'\\','/');
    for(std::size_t at=0;at<=text.size();)
    {
        const std::size_t end=text.find('/',at);
        const std::string part=text.substr(at,end==std::string::npos?text.size()-at:end-at);
        if(part=="..") {if(segments.empty())return false;segments.pop_back();}
        else if(!part.empty()&&part!=".")
        {
            if(part.back()=='.'||part.back()==' ')return false;
            segments.push_back(part);
        }
        if(end==std::string::npos)break;at=end+1;
    }
    if(segments.empty())return false;
    for(const auto& part:segments){if(!output.empty())output+='/';output+=part;}
    return true;
}

struct IncludeFile
{
    std::string scope,name;
    std::vector<char> bytes;
};

class NativeShaderIncludes:public ID3DInclude
{
    std::string family_;
    std::map<const void*,std::unique_ptr<IncludeFile>> files_;
    std::string failure_;
    cache::Session* cache_;

    static IReader* OpenPath(const char* path)
    {
        char name[MAX_PATH];
        const size_t length=std::strlen(path);
        if(length>=sizeof(name))return nullptr;
        std::memcpy(name,path,length+1);
        std::replace(name,name+length,'/','\\');
        return FS.r_open("$game_shaders$",name);
    }

    bool Read(const std::string& scope,const std::string& name,
        LPCVOID* data,UINT* bytes)
    {
        const std::string path="r4/"+scope+"/"+name;
        if(path.size()>=MAX_PATH)return false;
        // SoC VFS indexes Windows separators and only lowercases the lookup.
        IReader* reader=OpenPath(path.c_str());
        if(!reader){cache::Observe(cache_,path.c_str(),false,nullptr,0);return false;}
        const u32 size=reader->length();
        if(size==~u32(0)){cache::DisableStore(cache_);FS.r_close(reader);return false;}
        cache::Observe(cache_,path.c_str(),true,reader->pointer(),size);
        std::unique_ptr<IncludeFile> file(new IncludeFile);
        file->scope=scope;file->name=name;file->bytes.resize(std::size_t(size)+1);
        if(size)std::memcpy(file->bytes.data(),reader->pointer(),size);
        file->bytes[size]=0;FS.r_close(reader);
        *data=file->bytes.data();*bytes=size;
        files_.emplace(*data,std::move(file));
        return true;
    }
public:
    NativeShaderIncludes(const char* family,cache::Session* session):family_(family),cache_(session){}
    static bool Unchanged(const char* path,const char* expected)
    {
        IReader* reader=OpenPath(path);
        if(!reader)return !*expected; // Higher-priority fallback probe still absent.
        const u32 size=reader->length();
        const bool equal=size!=~u32(0) && cache::Matches(reader->pointer(),size,expected);
        FS.r_close(reader);
        return equal;
    }
    const std::string& Failure()const{return failure_;}
    HRESULT __stdcall Open(D3D_INCLUDE_TYPE,LPCSTR requested,LPCVOID parent,
        LPCVOID* data,UINT* bytes)override
    {
        if(!data||!bytes)return E_POINTER;
        *data=nullptr;*bytes=0;
        std::string name=requested?requested:"";std::replace(name.begin(),name.end(),'\\','/');
        if(name.empty()||name[0]=='/'||name.find(':')!=std::string::npos||name.size()>=MAX_PATH)
        {failure_="unsafe R4 shader include: "+name;return E_INVALIDARG;}
        std::string scope=family_,parent_dir;
        const auto owner=files_.find(parent);
        if(owner!=files_.end())
        {
            scope=owner->second->scope;
            const std::string& parent_name=owner->second->name;
            const std::size_t slash=parent_name.find_last_of('/');
            if(slash!=std::string::npos)parent_dir=parent_name.substr(0,slash+1);
        }
        const bool explicit_shared=name.compare(0,10,"r4/shared/")==0;
        if(explicit_shared){scope="shared";name.erase(0,10);parent_dir.clear();}
        else if(name.compare(0,3,"r4/")==0)
        {
            failure_="unsupported R4 include namespace: "+name;return E_INVALIDARG;
        }
        std::string root_name,local_name;
        const bool root_valid=Normalize(name,root_name);
        const bool local_valid=!explicit_shared&&!parent_dir.empty()&&Normalize(parent_dir+name,local_name);
        // Existing source includes are family-root-relative. Preserve that
        // priority; parent-relative lookup is only a same-namespace fallback.
        if(root_valid&&Read(scope,root_name,data,bytes))return S_OK;
        if(local_valid&&local_name!=root_name&&Read(scope,local_name,data,bytes))return S_OK;
        failure_=(root_valid||local_valid)?"missing R4 shader include: ":"unsafe R4 shader include: ";
        failure_+="r4/"+scope+"/"+name;
        if(owner!=files_.end())failure_+=" (from r4/"+owner->second->scope+"/"+owner->second->name+")";
        return (root_valid||local_valid)?HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND):E_INVALIDARG;
    }
    HRESULT __stdcall Close(LPCVOID data)override
    {
        const auto found=files_.find(data);
        if(found==files_.end())return E_INVALIDARG;
        files_.erase(found);return S_OK;
    }
};
}

HRESULT NativeCompileShaderDX11(const std::string& source,const char* family,
    const char* source_name,const D3D_SHADER_MACRO* macros,const char* entry,
    const char* target,UINT flags,ID3DBlob** code,std::string& error)
{
    error.clear();if(code)*code=nullptr;
    if(!code){error="R4 shader compile requires a bytecode output";return E_POINTER;}
    if(!KnownFamily(family)||!entry||!target)
    {error="R4 shader compile requires a known family, entry and target";return E_INVALIDARG;}
    const bool metrics=CacheOption("-cache_metrics");
    std::unique_ptr<cache::Session,decltype(&cache::End)> session(nullptr,cache::End);
    if(!CacheOption("-no_r4_shader_cache") && FS.path_exist("$app_data_root$")) {
        string_path root;
        FS.update_path(root,"$app_data_root$","");
        session.reset(cache::Begin(root,source.data(),source.size(),family,source_name,macros,entry,target,flags));
    }
    NativeShaderIncludes includes(family,session.get());
    const char* state="disabled";
    if(session) {
        const auto found=cache::Read(session.get(),NativeShaderIncludes::Unchanged,code);
        if(found==cache::Lookup::Hit) {
            if(metrics)Msg("* [r4_shader_cache] result=hit family=%s entry=%s target=%s key=%s compiled=0 stored=0",family,entry,target,cache::Key(session.get()));
            return S_OK;
        }
        state=found==cache::Lookup::Stale ? "stale" : found==cache::Lookup::Corrupt ? "corrupt" : "miss";
    }
    ID3DBlob* messages=nullptr;
    const HRESULT result=D3DCompile(source.data(),source.size(),source_name,macros,
        &includes,entry,target,flags,0,code,&messages);
    if(FAILED(result))
    {
        error="R4 shader ["+std::string(family)+"] "+(source_name?source_name:"<generated>")+" ("+entry+", "+target+"): ";
        if(!includes.Failure().empty())error+=includes.Failure()+"\n";
        if(messages)error.append(static_cast<const char*>(messages->GetBufferPointer()),messages->GetBufferSize());
        else if(includes.Failure().empty())error+="D3DCompile failed";
    }
    if(messages)messages->Release();
    const bool stored=SUCCEEDED(result) && cache::Write(session.get(),*code);
    if(metrics)Msg("* [r4_shader_cache] result=%s family=%s entry=%s target=%s key=%s compiled=1 stored=%u",state,family,entry,target,cache::Key(session.get()),unsigned(stored));
    return result;
}
