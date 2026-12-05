#include "stdafx.h"
#include "NativeShaderCompilerDX11.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeDeviceDX11.h"
#include "NativeResourceDataDX11.h"
#include "NativeDDSQueue.h"
#include "../xrCore/xrCpuTasks.h"
#include "../xrCore/xrLoadMetrics.h"
#include "NativeTextureSourcePlan.h"
#include "NativeTextureSourceNormalizeDX11.h"
#include "NativeSourceTextureJPEG.h"
#include "RenderBackendStatistics.h"
#include "xrTheora_Surface.h"
#include "tntQAVI.h"
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <memory>
#include <sstream>
#include <limits>

#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")
#pragma comment(lib,"ole32.lib")
#pragma comment(lib,"windowscodecs.lib")

RenderBackendStatistics& NativeStatisticsDX11();
namespace nr = native_resource_data;
namespace
{
template<class T> void ReleaseCOM(T*& p) { if(p) p->Release();p=0; }
void Check(HRESULT hr,const char* operation)
{ if(FAILED(hr)) Debug.fatal(DEBUG_INFO,"Native DX11 %s failed: 0x%08x",operation,unsigned(hr)); }
void Fail(const std::string& message)
{ Debug.fatal(DEBUG_INFO,"Native DX11 resource: %s",message.c_str()); }
std::vector<unsigned char> ReadFile(const char* path)
{
    IReader* r=FS.r_open(path);
    if(!r) {Fail(std::string("cannot open ")+path);return {};}
    const unsigned char* p=static_cast<const unsigned char*>(r->pointer());
    std::vector<unsigned char> bytes(p,p+r->length());FS.r_close(r);return bytes;
}
// Logical representations in flight, including the borrowed VFS reader backing.
// This is not a physical allocation or process working-set measurement.
struct DDSMetrics
{
    xr_load_metrics::TempBytes temporary;
    std::uint64_t current=0;
    nr::LoadMetrics callbacks={this,Temporary,Copied};
    static void Temporary(void* p,std::int64_t delta)
    {DDSMetrics& m=*static_cast<DDSMetrics*>(p);m.current=static_cast<std::uint64_t>(static_cast<std::int64_t>(m.current)+delta);m.temporary.Set(m.current);}
    static void Copied(void*,std::uint64_t bytes){xr_load_metrics::Copied(bytes);}
    nr::LoadMetrics* Get(){return xr_load_metrics::Enabled()?&callbacks:nullptr;}
};
struct DDSReader
{
    IReader* reader=nullptr;
    nr::PayloadScope backing;
    explicit DDSReader(nr::LoadMetrics* metrics):backing(metrics){}
    ~DDSReader(){if(reader)FS.r_close(reader);}
    bool Open(const char* path){reader=FS.r_open(path);if(reader)backing.Set(reader->length());return reader!=nullptr;}
    const unsigned char* data()const{return static_cast<const unsigned char*>(reader->pointer());}
    size_t size()const{return reader->length();}
};
std::uint64_t DDSClockMicros()
{
    if(!xr_load_metrics::Enabled())return 0;
    LARGE_INTEGER value,frequency;QueryPerformanceCounter(&value);QueryPerformanceFrequency(&frequency);
    return static_cast<std::uint64_t>(value.QuadPart/frequency.QuadPart)*1000000u+
        static_cast<std::uint64_t>(value.QuadPart%frequency.QuadPart)*1000000u/frequency.QuadPart;
}
std::string DDSPathKey(std::string path)
{
    for(char& c:path){if(c=='/')c='\\';else if(c>='A'&&c<='Z')c=char(c-'A'+'a');}
    return path;
}
unsigned TextureLOD(const std::string& name)
{
    if(pSettings && pSettings->section_exist("reduce_lod_texture_list")) {
        const CInifile::Sect& s=pSettings->r_section("reduce_lod_texture_list");
        for(auto i=s.Data.begin();i!=s.Data.end();++i)
            if(strstr(name.c_str(),i->first.c_str())) return psTextureLOD<1?0:(psTextureLOD<3?1:2);
    }
    return psTextureLOD<2?0:(psTextureLOD<4?1:2);
}
unsigned DDSLoadEncodeLanes()
{
#ifdef _M_X64
    // Honour the engine's serial mode. During a loading batch the regular
    // workers can still be parsing other DDS while this mip is compressed.
    if (!xr_cpu_tasks::BackgroundAvailable()) return 1;
    DWORD_PTR affinity = 0, system = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &affinity, &system)) return 1;
    if (!affinity) {
        // A process spanning processor groups may have no single process mask.
        SYSTEM_INFO info = {};
        GetSystemInfo(&info);
        affinity = info.dwActiveProcessorMask;
    }
    unsigned available = 0;
    while (affinity) {
        affinity &= affinity - 1;
        ++available;
    }
    // Keep headroom for DDS parsing and the driver. This is a ceiling for
    // one large mip, including the render owner which also compresses rows.
    const unsigned limit = (std::min)(8u, (std::max)(1u, available));
    const char* token = Core.Params;
    while (*token) {
        token += strspn(token, " \t");
        const size_t length = strcspn(token, " \t");
        if (length == sizeof("-dds_load_lanes") - 1 && !strncmp(token, "-dds_load_lanes", length)) {
            const char* value = token + length;
            value += strspn(value, " \t");
            if (*value >= '1' && *value <= '8' && (!value[1] || value[1]==' ' || value[1]=='\t'))
                return (std::min)(limit, unsigned(*value - '0'));
            break;
        }
        token += length;
    }
    return (std::min)(limit, (std::max)(1u, available / 2));
#else
    return 1;
#endif
}
struct StateSpec
{
    unsigned blend=0,alpha=32,program=0;
    bool ztest=false,zwrite=false,atest=false,clamp=true,anisotropic=false;
    std::string Key()const
    {
        std::ostringstream s;s<<blend<<','<<alpha<<','<<ztest<<zwrite<<atest<<clamp<<anisotropic;
        return s.str();
    }
};
struct NativeState
{
    StateSpec spec;
    unsigned references=0;
    ID3D11BlendState* blend=0;ID3D11DepthStencilState* depth=0;
    ~NativeState(){ReleaseCOM(blend);ReleaseCOM(depth);}
};
struct UIConstants {float viewport[2],alpha_ref,alpha_test;unsigned mode,program;float alpha_reference_precision,pad;};

ID3DBlob* Compile(const char* entry,const char* target)
{
    const char* file=std::string(entry)=="VSColor"?"ui_color.vs":entry[0]=='V'?"ui.vs":"ui.ps";
    const std::string source=std::string("#include \"")+file+"\"\n";
    ID3DBlob* code=0;std::string error;
    HRESULT hr=NativeCompileShaderDX11(source,"ui","Native UI SoC",nullptr,entry,target,D3DCOMPILE_ENABLE_STRICTNESS,&code,error);
    if(FAILED(hr))Fail(error.c_str());
    Check(hr,"compile UI shader");return code;
}
// The two startup Lua programs have a small, explicit DSL contract. Strip only
// whitespace/comments; reject any other source instead of guessing its meaning.
std::string ScriptTokens(const std::vector<unsigned char>& bytes)
{
    std::string out;bool quoted=false;
    for(size_t i=0;i<bytes.size();++i) {
        char c=char(bytes[i]);
        if(!quoted && c=='-' && i+1<bytes.size() && bytes[i+1]=='-') {while(i<bytes.size()&&bytes[i]!='\n')++i;continue;}
        if(c=='"')quoted=!quoted;
        if(quoted||!std::isspace(static_cast<unsigned char>(c)))out+=c;
    }
    return out;
}
}

struct NativeTextureDX11
{
    std::string name;unsigned references=1,memory_bytes=0,source_memory_bytes=0;
    bool loaded=false,external=false,sequence_cycle=false,detail_mips=false;
    bool dds_pending=false;
    std::string dds_path;unsigned dds_skip=0;
    // Immutable VFS source selected on first load. dds_skip stays fixed across resets.
    std::string reload_path;
    unsigned source_mips=0;
    unsigned sequence_mspf=0,sequence_index=0,play_time=0xffffffff;
    nr::Image image;
    std::uint64_t cpu_payload=0,gpu_payload=0;
    void CpuPayload(std::uint64_t bytes){xr_load_metrics::Retained(static_cast<long long>(bytes)-static_cast<long long>(cpu_payload),0);cpu_payload=bytes;}
    void GpuPayload(std::uint64_t bytes){xr_load_metrics::Retained(0,static_cast<long long>(bytes)-static_cast<long long>(gpu_payload));gpu_payload=bytes;}
    void DiscardUploadedPixels()
    {
        // A completed batch entry can still supply its normalized image to late aliases.
        if (!view || reload_path.empty() || !dds_path.empty() || image.levels.empty()) return;
        std::vector<nr::ImageLevel>().swap(image.levels);
        CpuPayload(0);
    }
    NativeTextureDescDX11 desc={};
    ID3D11Texture2D* texture=0;ID3D11ShaderResourceView* view=0;
    CTheoraSurface* theora=0;CAviPlayerCustom* avi=0;
    std::vector<NativeTextureDX11*> sequence;
    std::vector<unsigned char> video_pixels;
    ~NativeTextureDX11(){CpuPayload(0);GpuPayload(0);ReleaseCOM(view);ReleaseCOM(texture);xr_delete(theora);xr_delete(avi);}
};
struct NativeMaterialDX11
{
    std::string name,key,texture_key;
    unsigned references=1;
    NativeMaterialDescDX11 desc={};
    NativeState* state=0;
    unsigned program=0;
    std::vector<NativeTextureDX11*> textures;
};
struct NativeUIGeometryDX11 {unsigned references=1;UIGeometryKind kind;};

struct NativeRenderResourcesDX11::Impl
{
    NativeDeviceDX11& owner;
    std::map<std::string,NativeTextureDX11*> textures;
    std::map<std::string,NativeMaterialDX11*> materials;
    std::map<std::string,nr::Material> library;
    bool library_loaded=false;
    bool deferred_texture_loading=false;
    using DDSKey=std::pair<std::string,unsigned>;
    std::unique_ptr<native_dds::Queue> dds_queue;
    std::map<DDSKey,std::vector<NativeTextureDX11*>> dds_pending;
    std::map<DDSKey,std::vector<NativeTextureDX11*>> dds_completed;
    bool texture_batch=false;
    unsigned dds_encode_lanes=1;
    bool dds_ready_first=true;
    std::uint64_t batch_ready_drains=0,batch_ordered_drains=0;
    std::uint64_t batch_id=0,batch_device=0,batch_wait_us=0,batch_duplicates=0,batch_direct=0,batch_owner=0,batch_references=0;
    static const size_t dds_budget=32u*1024*1024;
    std::map<std::string,std::unique_ptr<NativeState>> states;
    NativeUIGeometryDX11* geometries[3]={};
    const NativeUIGeometryDX11* geometry=0;
    NativeMaterialDX11* material=0;NativeState* bound_state=0;
    std::string bound_textures;
    NativeTextureDX11* active[16]={};
    unsigned max_anisotropy=4;float mip_bias=-.5f;
    unsigned alpha_ref=0,width=1,height=1;
    bool target_format_valid=false;float target_alpha_reference_precision=0;
    bool scissor=false;Irect scissor_rect={};NativeCullModeDX11 cull=NativeCullCounterClockwise;
    std::uint64_t generation=0;
    ID3D11VertexShader *vs=0,*vs_color=0;ID3D11PixelShader* ps=0;
    ID3D11InputLayout *layout=0,*layout_color=0;
    ID3D11Buffer *constants=0,*vertices=0,*quad_indices=0,*fan_indices=0;
    ID3D11Texture2D* clear_texture=0;unsigned clear_width=0,clear_height=0,clear_color=0;
    DXGI_FORMAT clear_format=DXGI_FORMAT_UNKNOWN;
    unsigned vertex_capacity=0,locked_count=0,locked_stride=0,vertex_stride=28,fan_capacity=0;
    std::map<std::string,ID3D11SamplerState*> samplers;
    std::map<unsigned,ID3D11RasterizerState*> rasters;
    explicit Impl(NativeDeviceDX11& d):owner(d){}
    NativeDeviceDX11::View View() {return owner.BorrowedView();}
    void Invalidate()
    {bound_state=0;bound_textures.clear();memset(active,0,sizeof(active));material=0;geometry=0;target_format_valid=false;}
    void ReleaseGPU()
    {
        CancelTextureBatch(true);
        ReleaseCOM(vs);ReleaseCOM(vs_color);ReleaseCOM(ps);ReleaseCOM(layout);ReleaseCOM(layout_color);
        ReleaseCOM(constants);ReleaseCOM(vertices);ReleaseCOM(quad_indices);ReleaseCOM(fan_indices);
        ReleaseCOM(clear_texture);
        vertex_capacity=fan_capacity=0;
        for(auto& p:samplers)ReleaseCOM(p.second);samplers.clear();
        for(auto& p:rasters)ReleaseCOM(p.second);rasters.clear();
        for(auto& p:states){ReleaseCOM(p.second->blend);ReleaseCOM(p.second->depth);}
        for(auto& p:textures) {
            p.second->GpuPayload(0);ReleaseCOM(p.second->view);ReleaseCOM(p.second->texture);
            for(auto* frame:p.second->sequence){frame->GpuPayload(0);ReleaseCOM(frame->view);ReleaseCOM(frame->texture);}
            // User surfaces must be rebound by their explicit owner after recreation.
        }
        Invalidate();
    }
    void CheckGeneration()
    {
        auto v=View();if(!v.device)Fail("GPU operation without a live native device");
        if(generation!=v.device_generation){ReleaseGPU();generation=v.device_generation;}
    }
    void LoadLibrary()
    {
        if(library_loaded)return;
        string_path path;FS.update_path(path,"$game_data$","shaders.xr");
        auto bytes=ReadFile(path);std::string error;
        if(!nr::ParseLibrary(bytes.data(),bytes.size(),library,error))Fail(error+": shaders.xr");
        library_loaded=true;
    }
    bool ResolveDDSPath(const std::string& name,string_path& path,bool& stable,bool report=true,bool* substituted=nullptr)
    {
        stable=true;
        if(substituted)*substituted=false;
        // SoC resolves missing authored bump maps before the level/save search,
        // even when those roots contain a file with the requested name. Keep
        // the requested texture identity while loading the source dummy bytes.
        if(!FS.exist(path,"$game_textures$",name.c_str(),".dds")&&strstr(name.c_str(),"_bump")){
            if(substituted)*substituted=true;
            if(report)Msg("! auto-generated bump map: %s",name.c_str());
            const char* dummy=strstr(name.c_str(),"_bump#")?"ed\\ed_dummy_bump#":"ed\\ed_dummy_bump";
            R_ASSERT2(FS.exist(path,"$game_textures$",dummy,".dds"),dummy);
        } else if(!FS.exist(path,"$level$",name.c_str(),".dds")) {
            if(FS.exist(path,"$game_saves$",name.c_str(),".dds")) {
                stable=false; // A subsequent save can replace its thumbnail in this process.
            } else if(!FS.exist(path,"$game_textures$",name.c_str(),".dds")) {
                if(report)Msg("Can't find texture '%s'",name.c_str());return false;
            }
        }
        return true;
    }
    bool FinishDDS(NativeTextureDX11& t,const char* path,unsigned skip,const void* encoded,size_t encoded_size,
        nr::Image&& source,std::string& error,nr::LoadMetrics* metrics)
    {
        const bool cube=source.faces==6;
        skip=cube?0:skip;
        const bool compressed=source.format==nr::BC1||source.format==nr::BC2||source.format==nr::BC3;
        native_texture_source::Input input={{source.width,source.height,source.mips},skip,compressed,cube};
        native_texture_source::Plan plan;
        // Selected source D3D9 GetDeviceCaps: MaxTextureWidth/Height=16384.
        // These are the R2 reference limits, independent of native DX11 caps.
        if(!native_texture_source::Build(input,{16384,16384,16384},plan)){
            Fail("invalid source DDS layout: "+std::string(path));return false;
        }
        const auto device=View();
        HRESULT normalized;
        {xr_load_metrics::Scope phase(xr_load_metrics::DdsNormalize);
         normalized=NativeNormalizeSourceDDSDX11(device.device,device.context,
            encoded,encoded_size,std::move(source),plan,t.image,error,metrics,texture_batch ? dds_encode_lanes : 1);}
        t.CpuPayload(nr::PayloadBytes(t.image));
        if(FAILED(normalized)){Fail("source DDS normalization: "+error+": "+path);return false;}
        if(t.image.width!=plan.final.width||t.image.height!=plan.final.height||
           t.image.mips!=plan.final.mips||t.image.faces!=plan.faces||
           t.image.levels.size()!=size_t(plan.final.mips)*plan.faces){
            Fail("normalized DDS differs from source layout: "+std::string(path));return false;
        }
        t.desc.width=t.image.width;t.desc.height=t.image.height;t.desc.mip_count=t.image.mips;
        t.source_mips=t.image.mips;
        t.desc.cube=t.image.faces==6;
        t.memory_bytes=unsigned(t.cpu_payload);
        // Keep physical CPU payload accounting separate from R2's public
        // file-size estimate and its original 28-bit MemoryUsage field.
        t.source_memory_bytes=native_texture_source::SourceMemoryBytes(skip,t.image.mips,unsigned(encoded_size))&0x0fffffffu;
        return true;
    }
    bool DecodeDDSBytes(NativeTextureDX11& t,const char* path,unsigned skip,const unsigned char* encoded,size_t encoded_size,nr::LoadMetrics* metrics)
    {
        std::string error;
        // Parse the complete authored image. R2 applies LOD only after D3DX's
        // initial dimension/format normalization, not to the DDS header sizes.
        nr::Image source;
        // The source loader detects the file container, not its .dds suffix.
        // Keep original encoded bytes for the same source resize/LOD plan.
        const bool dds=encoded_size>=4 && memcmp(encoded,"DDS ",4)==0;
        bool decoded;
        {xr_load_metrics::Scope phase(xr_load_metrics::DdsParse);
         decoded=dds?nr::ParseDDS(encoded,encoded_size,0,source,error,metrics):
            SUCCEEDED(NativeDecodeSourceTextureJPEG(encoded,encoded_size,source,error));}
        nr::PayloadScope source_payload(metrics,nr::MetricsPayload(metrics,source));
        if(!decoded) {
            Fail(error+": "+path);return false;
        }
        source_payload.Set(0);
        return FinishDDS(t,path,skip,encoded,encoded_size,std::move(source),error,metrics);
    }
    bool ReadDDS(NativeTextureDX11& t,const char* path,unsigned skip)
    {
        DDSMetrics load_metrics;nr::LoadMetrics* metrics=load_metrics.Get();
        // Keep the VFS reader alive through normalization; no full-file copy.
        DDSReader bytes(metrics);
        {xr_load_metrics::Scope phase(xr_load_metrics::DdsRead);
         if(!bytes.Open(path)){Fail(std::string("cannot open ")+path);return false;}}
        return DecodeDDSBytes(t,path,skip,bytes.data(),bytes.size(),metrics);
    }
    bool LoadDDS(NativeTextureDX11& t,const std::string& name,bool sequence_frame=false)
    {
        string_path path;bool stable;
        if(!ResolveDDSPath(name,path,stable))return false;
        const unsigned skip=TextureLOD(nr::Lower(path));
        if(!ReadDDS(t,path,skip))return false;
        if(stable && !sequence_frame && t.image.faces==1) {
            t.reload_path=path;
            t.dds_skip=skip;
        }
        return true;
    }
    bool RestoreDDS(NativeTextureDX11& t)
    {
        NativeTextureDX11 decoded;
        if(!ReadDDS(decoded,t.reload_path.c_str(),t.dds_skip))return false;
        if(decoded.image.width!=t.image.width || decoded.image.height!=t.image.height ||
           decoded.image.format!=t.image.format || decoded.image.faces!=t.image.faces ||
           decoded.image.mips!=t.source_mips) {
            Fail("DDS layout changed while restoring '"+t.name+"': "+t.reload_path);
            return false;
        }
        // The published image (including a late batch alias) may have more
        // mips than the normalized file even when this owner isn't a detail.
        if(t.image.mips!=t.source_mips) {
            DDSMetrics metrics;
            HRESULT hr=NativeCompleteDetailMipsDX11(decoded.image,metrics.Get());
            if(FAILED(hr) || decoded.image.mips!=t.image.mips) {
                Fail("cannot restore generated DDS mips for '"+t.name+"': "+t.reload_path);
                return false;
            }
            decoded.CpuPayload(nr::PayloadBytes(decoded.image));
        }
        t.image=std::move(decoded.image);
        const auto bytes=decoded.cpu_payload;
        decoded.CpuPayload(0);
        t.CpuPayload(bytes);
        if(xr_load_metrics::Enabled())
            Msg("* DDS restore texture=%s skip=%u",t.name.c_str(),t.dds_skip);
        return true;
    }
    void LogTextureBatch(const char* reason)
    {
        if(!xr_load_metrics::Enabled()||!dds_queue)return;
        const auto stats=dds_queue->GetStats();
        if(!stats.submitted&&!batch_direct&&!batch_duplicates)return;
        Msg("* DDS batch id=%llu end=%s submitted=%llu taken=%llu owner=%llu duplicates=%llu reused_refs=%llu direct=%llu busy=%llu oversized=%llu cancelled=%llu reserved=%llu peak_reserved=%llu budget=%llu owner_wait_us=%llu worker_parse_sum_us=%llu ready_drains=%llu ordered_drains=%llu",
            batch_id,reason,stats.submitted,stats.taken,batch_owner,batch_duplicates,batch_references,batch_direct,stats.busy,stats.oversized,
            stats.cancelled,stats.reserved_bytes,stats.peak_reserved_bytes,static_cast<std::uint64_t>(dds_budget),batch_wait_us,stats.parse_us,
            batch_ready_drains,batch_ordered_drains);
        Msg("* DDS load encode_lanes=%u",dds_encode_lanes);
    }
    void CancelTextureBatch(bool device=false)
    {
        if(dds_queue){if(device)dds_queue->CancelDevice();else dds_queue->CancelLevel();}
        for(auto& group:dds_pending)for(auto* texture:group.second){
            texture->dds_pending=false;texture->dds_path.clear();texture->reload_path.clear();
        }
        dds_pending.clear();
        ReleaseCompletedDDS();LogTextureBatch(device?"device_cancel":"level_cancel");
        dds_queue.reset();texture_batch=false;
    }
    void BeginTextureBatch()
    {
        R_ASSERT2(!texture_batch,"nested native DDS batch");
        CheckGeneration();
        dds_queue.reset(new native_dds::Queue(dds_budget,xr_load_metrics::Enabled()));
        texture_batch=true;batch_device=View().device_generation;++batch_id;
        dds_encode_lanes=DDSLoadEncodeLanes();
        dds_ready_first=strstr(Core.Params,"-dds_ordered_drain")==nullptr;
        batch_ready_drains=batch_ordered_drains=0;
        batch_wait_us=batch_duplicates=batch_direct=batch_owner=batch_references=0;
        for(auto& entry:textures)if(!entry.second->loaded)QueueTexture(*entry.second);
    }
    void PublishDDSAlias(const NativeTextureDX11& source,NativeTextureDX11& alias)
    {
        alias.image=source.image;xr_load_metrics::Copied(source.cpu_payload);alias.CpuPayload(source.cpu_payload);
        alias.desc=source.desc;alias.source_mips=source.source_mips;
        alias.memory_bytes=source.memory_bytes;alias.source_memory_bytes=source.source_memory_bytes;alias.loaded=true;
    }
    bool CompleteDDS(const DDSKey& key)
    {
        if(!dds_queue)return false;
        if(batch_device!=View().device_generation){CancelTextureBatch(true);return false;}
        auto found=dds_pending.find(key);if(found==dds_pending.end())return false;
        native_dds::Prepared prepared;
        const std::uint64_t wait_start=DDSClockMicros();
        const bool taken=dds_queue->Take(key.first,key.second,prepared,true);
        batch_wait_us+=DDSClockMicros()-wait_start;
        if(!taken||!dds_queue->IsCurrent(prepared)){
            // A cancelled generation is never published. The next owner bind
            // can use the unchanged synchronous loader for its live texture.
            CancelTextureBatch(true);return false;
        }
        auto aliases=std::move(found->second);dds_pending.erase(found);
        for(auto* alias:aliases){alias->dds_pending=false;alias->loaded=true;}
        xr_load_metrics::Copied(prepared.copied_bytes);
        if(!prepared.ok){for(auto* alias:aliases)alias->dds_path.clear();Fail(prepared.error+": "+key.first);return false;}
        DDSMetrics load_metrics;nr::LoadMetrics* metrics=load_metrics.Get();
        nr::PayloadScope encoded_payload(metrics,metrics?prepared.encoded.size():0);
        NativeTextureDX11& first=*aliases.front();
        if(!FinishDDS(first,key.first.c_str(),key.second,prepared.encoded.data(),prepared.encoded.size(),
            std::move(prepared.image),prepared.error,metrics)){for(auto* alias:aliases)alias->dds_path.clear();return false;}
        ++batch_owner;
        // Distinct resource identities may resolve to one dummy/source file.
        // Normalize once and keep alias sources until this batch closes.
        for(size_t alias_index=1;alias_index<aliases.size();++alias_index)PublishDDSAlias(first,*aliases[alias_index]);
        dds_completed.emplace(key,aliases);
        for(auto* alias:aliases)Upload(*alias);
        return true;
    }
    void DrainOneDDS()
    {
        DDSKey key;
        if(dds_ready_first && dds_queue->FirstReady(key.first,key.second)) {
            ++batch_ready_drains;
        } else {
            key=dds_pending.begin()->first;
            ++batch_ordered_drains;
        }
        CompleteDDS(key);
    }
    void DrainDDS()
    {while(!dds_pending.empty())DrainOneDDS();}
    void ReleaseCompletedDDS()
    {
        for(auto& group:dds_completed)for(auto* texture:group.second) {
            texture->dds_path.clear();
            texture->DiscardUploadedPixels();
        }
        dds_completed.clear();
    }
    void FinishTextureBatch()
    {
        if(!texture_batch)return;
        DrainDDS();if(!dds_queue)return;
        LogTextureBatch("finish");
        ReleaseCompletedDDS();dds_queue.reset();texture_batch=false;
    }
    void DetachDDS(NativeTextureDX11& texture)
    {
        if(texture.dds_path.empty())return;
        const DDSKey key(texture.dds_path,texture.dds_skip);
        if(!texture.dds_pending){
            auto completed=dds_completed.find(key);texture.dds_path.clear();
            if(completed!=dds_completed.end()){
                auto& aliases=completed->second;aliases.erase(std::remove(aliases.begin(),aliases.end(),&texture),aliases.end());
                if(aliases.empty())dds_completed.erase(completed);
            }
            return;
        }
        auto found=dds_pending.find(key);
        texture.dds_pending=false;texture.dds_path.clear();
        if(found==dds_pending.end())return;
        auto& aliases=found->second;aliases.erase(std::remove(aliases.begin(),aliases.end(),&texture),aliases.end());
        if(aliases.empty()){
            // No worker holds a resource pointer. Retire the unreferenced job
            // and its reservation without normalizing or creating a GPU object.
            native_dds::Prepared discarded;
            const std::uint64_t wait_start=DDSClockMicros();dds_queue->Take(key.first,key.second,discarded,true);
            batch_wait_us+=DDSClockMicros()-wait_start;xr_load_metrics::Copied(discarded.copied_bytes);
            dds_pending.erase(found);
        }
    }
    bool QueueTexture(NativeTextureDX11& texture)
    {
        if(!texture_batch||!dds_queue||texture.loaded||texture.external||texture.dds_pending)return false;
        if(batch_device!=View().device_generation){CancelTextureBatch(true);return false;}
        const std::string& name=texture.name;
        if(name=="$null"||name.find("$user$")!=std::string::npos)return false;
        string_path path;
        if(FS.exist(path,"$game_textures$",name.c_str(),".ogm")||FS.exist(path,"$game_textures$",name.c_str(),".avi")||
            FS.exist(path,"$game_textures$",name.c_str(),".seq")){++batch_direct;return false;}
        bool substituted=false,stable;
        if(!ResolveDDSPath(name,path,stable,false,&substituted)){++batch_direct;return false;}
        DDSMetrics load_metrics;nr::LoadMetrics* metrics=load_metrics.Get();DDSReader bytes(metrics);
        {xr_load_metrics::Scope phase(xr_load_metrics::DdsRead);
         if(!bytes.Open(path)){texture.loaded=true;Fail(std::string("cannot open ")+path);return true;}}
        // Non-DDS containers keep their original owner-side decoder path.
        if(bytes.size()<4||memcmp(bytes.data(),"DDS ",4)!=0){++batch_direct;return false;}
        const bool cube=bytes.size()>=116&&(nr::Read32(bytes.data()+112)&0x200)!=0;
        const unsigned skip=cube?0:TextureLOD(nr::Lower(path));
        texture.dds_skip=skip;
        if(stable && !cube)texture.reload_path=path;
        else texture.reload_path.clear();
        const DDSKey key(DDSPathKey(path),skip);
        const auto completed=dds_completed.find(key);
        if(completed!=dds_completed.end()){
            ++batch_duplicates;PublishDDSAlias(*completed->second.front(),texture);
            texture.dds_path=key.first;texture.dds_skip=key.second;completed->second.push_back(&texture);
            if(substituted)Msg("! auto-generated bump map: %s",name.c_str());Upload(texture);return true;
        }
        if(dds_pending.find(key)!=dds_pending.end()){
            ++batch_duplicates;
        }else{
            native_dds::SubmitStatus status;
            for(;;){
                status=dds_queue->Submit(key.first,key.second,bytes.data(),bytes.size());
                if(status!=native_dds::SubmitStatus::Busy||dds_pending.empty())break;
                DrainOneDDS();
                if(!dds_queue)return false;
            }
            if(status!=native_dds::SubmitStatus::Queued&&status!=native_dds::SubmitStatus::Duplicate){
                // Oversized input runs alone through the original synchronous
                // path. Busy cannot grow a second unbounded raw/parsed backlog.
                DrainDDS();++batch_direct;texture.loaded=true;
                if(substituted)Msg("! auto-generated bump map: %s",name.c_str());
                if(DecodeDDSBytes(texture,path,skip,bytes.data(),bytes.size(),metrics))Upload(texture);
                return true;
            }
        }
        if(substituted)Msg("! auto-generated bump map: %s",name.c_str());
        dds_pending[key].push_back(&texture);texture.dds_pending=true;texture.dds_path=key.first;texture.dds_skip=key.second;
        return true;
    }

    void Upload(NativeTextureDX11& t)
    {
        if(t.view||t.external||!t.desc.width)return;
        CheckGeneration();auto v=View();
        if(t.image.levels.empty() && !t.reload_path.empty() && !RestoreDDS(t))return;
        if(t.detail_mips && t.image.faces==1 && !t.image.levels.empty()) {
            DDSMetrics load_metrics;
            const auto old_mips=t.image.mips;
            const HRESULT hr=NativeCompleteDetailMipsDX11(t.image,load_metrics.Get());
            if(hr==S_OK) {
                t.desc.mip_count=t.image.mips;
                t.CpuPayload(nr::PayloadBytes(t.image));
                t.memory_bytes=unsigned(t.cpu_payload);
                if(xr_load_metrics::Enabled())Msg("* R4 grass atlas %s: %ux%u, mips %u -> %u",
                    t.name.c_str(),t.image.width,t.image.height,old_mips,t.image.mips);
            } else if(FAILED(hr)) Msg("! R4 grass atlas %s: mip generation failed (0x%08x)",t.name.c_str(),unsigned(hr));
        }
        D3D11_TEXTURE2D_DESC d={};d.Width=t.desc.width;d.Height=t.desc.height;d.MipLevels=t.desc.mip_count;
        d.ArraySize=t.desc.cube?6:1;d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        d.Usage=D3D11_USAGE_DEFAULT;d.MiscFlags=t.desc.cube?D3D11_RESOURCE_MISC_TEXTURECUBE:0;
        if(t.desc.video)d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        else {
            switch(t.image.format) {
            case nr::BC1:d.Format=DXGI_FORMAT_BC1_UNORM;break;
            case nr::BC2:d.Format=DXGI_FORMAT_BC2_UNORM;break;
            case nr::BC3:d.Format=DXGI_FORMAT_BC3_UNORM;break;
            case nr::BGR565:d.Format=DXGI_FORMAT_B5G6R5_UNORM;break;
            case nr::BGRA5551:d.Format=DXGI_FORMAT_B5G5R5A1_UNORM;break;
            case nr::BGRA4444:d.Format=DXGI_FORMAT_B4G4R4A4_UNORM;break;
            case nr::RGBA32F:d.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;break;
            default:d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;break;
            }
        }
        std::vector<D3D11_SUBRESOURCE_DATA> data(t.image.levels.size());
        for(size_t i=0;i<data.size();++i){data[i].pSysMem=t.image.levels[i].bytes.data();data[i].SysMemPitch=t.image.levels[i].row_pitch;}
        D3D11_SUBRESOURCE_DATA video={};
        if(t.desc.video){video.pSysMem=t.video_pixels.data();video.SysMemPitch=t.desc.width*4;}
        // Static DDS only: video/external surfaces retain their existing accounting.
        xr_load_metrics::Scope phase(xr_load_metrics::DdsGpuCreate,t.cpu_payload!=0);
        ID3D11Texture2D* texture=0;
        const HRESULT texture_hr=v.device->CreateTexture2D(&d,t.desc.video?&video:(data.empty()?0:data.data()),&texture);
        if(FAILED(texture_hr)){
            char message[768];sprintf_s(message,sizeof(message),
                "create texture '%s' (%ux%u, %u mips, %u faces, DXGI %u, %u subresources)",
                t.name.c_str(),d.Width,d.Height,d.MipLevels,d.ArraySize,unsigned(d.Format),unsigned(data.size()));
            Check(texture_hr,message);
            return;
        }
        const HRESULT view_hr=v.device->CreateShaderResourceView(texture,0,&t.view);
        if(FAILED(view_hr)) {
            ReleaseCOM(texture);Check(view_hr,"create texture SRV");return;
        }
        t.texture=texture;
        t.GpuPayload(t.cpu_payload);
        t.DiscardUploadedPixels();
    }
    void Load(NativeTextureDX11& t)
    {
        if(t.dds_pending){const DDSKey key(t.dds_path,t.dds_skip);CompleteDDS(key);}
        if(t.loaded){Upload(t);return;}t.loaded=true;t.reload_path.clear();
        if(t.name=="$null"||t.name.find("$user$")!=std::string::npos)return;
        string_path path;
        if(FS.exist(path,"$game_textures$",t.name.c_str(),".ogm")) {
            t.theora=xr_new<CTheoraSurface>();t.play_time=0xffffffff;
            if(!t.theora->Load(path,TRUE)){Fail("cannot open OGM: "+t.name);return;}
            t.theora->Play(TRUE,Device.dwTimeContinual);
            t.desc.width=t.theora->Width(false);t.desc.height=t.theora->Height(false);
            t.desc.video_width=t.theora->Width(true);t.desc.video_height=t.theora->Height(true);
            t.desc.video=true;t.desc.mip_count=1;t.memory_bytes=t.desc.video_width*t.desc.video_height*4;
            t.source_memory_bytes=t.memory_bytes&0x0fffffffu;
            t.video_pixels.resize(size_t(t.desc.width)*t.desc.height*4);
        } else if(FS.exist(path,"$game_textures$",t.name.c_str(),".avi")) {
            t.avi=xr_new<CAviPlayerCustom>();if(!t.avi->Load(path)){Fail("cannot open AVI: "+t.name);return;}
            t.desc.width=t.desc.video_width=t.avi->m_dwWidth;t.desc.height=t.desc.video_height=t.avi->m_dwHeight;
            t.desc.video=true;t.desc.mip_count=1;t.memory_bytes=t.desc.width*t.desc.height*4;
            t.source_memory_bytes=t.memory_bytes&0x0fffffffu;
            t.video_pixels.resize(t.memory_bytes);
        } else if(FS.exist(path,"$game_textures$",t.name.c_str(),".seq")) {
            IReader* file=FS.r_open(path);R_ASSERT(file);string256 line;file->r_string(line,sizeof(line));
            if(!stricmp(line,"cycled")){t.sequence_cycle=true;file->r_string(line,sizeof(line));}
            const unsigned fps=atoi(line);if(!fps||fps>1000)Fail("invalid sequence frame rate: "+t.name);
            t.sequence_mspf=1000/fps;
            while(!file->eof()) {
                file->r_string(line,sizeof(line));_Trim(line);if(!line[0])continue;
                // R2 sequence frames use texture_load directly, not animated texture objects.
                NativeTextureDX11* frame=new NativeTextureDX11;frame->name=nr::TextureName(line);frame->loaded=true;
                frame->detail_mips=t.detail_mips;
                if(LoadDDS(*frame,frame->name,true)){Upload(*frame);t.sequence.push_back(frame);t.memory_bytes+=frame->memory_bytes;
                    t.source_memory_bytes=(t.source_memory_bytes+frame->source_memory_bytes)&0x0fffffffu;}
                else delete frame;
            }
            FS.r_close(file);
        } else LoadDDS(t,t.name);
        Upload(t);
    }
    NativeTextureDX11& Surface(NativeTextureDX11& t)
    {return t.sequence.empty()?t:*t.sequence[t.sequence_index];}
    void Prepare(NativeTextureDX11& t,unsigned time)
    {
        Load(t);
        if(!t.sequence.empty()) {
            unsigned frame=time/t.sequence_mspf,n=unsigned(t.sequence.size());
            unsigned i=frame%(t.sequence_cycle?n*2:n);
            if(i>=n)i=(n-1)-(i%n);t.sequence_index=i;Upload(*t.sequence[i]);return;
        }
        bool changed=false;
        if(t.theora && t.theora->Update(t.play_time!=0xffffffff?t.play_time:time)) {
            int position=0;t.theora->DecompressFrame(reinterpret_cast<u32*>(t.video_pixels.data()),t.desc.width-t.desc.video_width,position);
            VERIFY(unsigned(position)==t.desc.video_height*t.desc.width);changed=true;
        } else if(t.avi && t.avi->NeedUpdate()) {
            BYTE* frame=0;t.avi->GetFrame(&frame);memcpy(t.video_pixels.data(),frame,t.video_pixels.size());changed=true;
        }
        if(changed) {
            D3D11_BOX box={0,0,0,t.desc.video_width,t.desc.video_height,1};
            View().context->UpdateSubresource(t.texture,0,&box,t.video_pixels.data(),t.desc.width*4,0);
        }
    }
    void Programs()
    {
        CheckGeneration();if(vs)return;auto v=View();
        ID3DBlob* code=Compile("VS","vs_5_0");
        Check(v.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),0,&vs),"create UI VS");
        D3D11_INPUT_ELEMENT_DESC elements[]={{"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},{"COLOR",0,DXGI_FORMAT_R8G8B8A8_UNORM,0,16,D3D11_INPUT_PER_VERTEX_DATA,0},{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,20,D3D11_INPUT_PER_VERTEX_DATA,0}};
        Check(v.device->CreateInputLayout(elements,3,code->GetBufferPointer(),code->GetBufferSize(),&layout),"create UI layout");ReleaseCOM(code);
        code=Compile("VSColor","vs_5_0");Check(v.device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),0,&vs_color),"create UI color VS");
        Check(v.device->CreateInputLayout(elements,2,code->GetBufferPointer(),code->GetBufferSize(),&layout_color),"create UI color layout");ReleaseCOM(code);
        code=Compile("PS","ps_5_0");Check(v.device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),0,&ps),"create UI PS");ReleaseCOM(code);
        D3D11_BUFFER_DESC d={};d.ByteWidth=sizeof(UIConstants);d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        Check(v.device->CreateBuffer(&d,0,&constants),"create UI constants");
        std::vector<unsigned short> indices(4096*6);
        for(unsigned i=0;i<4096;++i){unsigned o=i*6,b=i*4;indices[o]=b;indices[o+1]=b+1;indices[o+2]=b+2;indices[o+3]=b+3;indices[o+4]=b+2;indices[o+5]=b+1;}
        d={};d.ByteWidth=unsigned(indices.size()*2);d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_INDEX_BUFFER;
        D3D11_SUBRESOURCE_DATA data={};data.pSysMem=indices.data();Check(v.device->CreateBuffer(&d,&data,&quad_indices),"create source quad indices");
    }
    void State(NativeState& state)
    {
        auto v=View();const StateSpec& s=state.spec;
        if(!state.blend) {
            D3D11_BLEND_DESC d={};auto& r=d.RenderTarget[0];r.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
            r.BlendOp=r.BlendOpAlpha=D3D11_BLEND_OP_ADD;r.SrcBlend=r.SrcBlendAlpha=D3D11_BLEND_ONE;r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_ZERO;
            switch(s.blend) {
            case 1:case 8:case 9:r.BlendEnable=TRUE;r.SrcBlend=r.SrcBlendAlpha=D3D11_BLEND_SRC_ALPHA;r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;break;
            case 2:r.BlendEnable=TRUE;r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_ONE;break;
            case 3:r.BlendEnable=TRUE;r.SrcBlend=D3D11_BLEND_DEST_COLOR;r.SrcBlendAlpha=D3D11_BLEND_DEST_ALPHA;break;
            case 4:case 6:r.BlendEnable=TRUE;r.SrcBlend=D3D11_BLEND_DEST_COLOR;r.SrcBlendAlpha=D3D11_BLEND_DEST_ALPHA;r.DestBlend=D3D11_BLEND_SRC_COLOR;r.DestBlendAlpha=D3D11_BLEND_SRC_ALPHA;break;
            case 5:r.BlendEnable=TRUE;r.SrcBlend=r.SrcBlendAlpha=D3D11_BLEND_SRC_ALPHA;r.DestBlend=r.DestBlendAlpha=D3D11_BLEND_ONE;break;
            }
            Check(v.device->CreateBlendState(&d,&state.blend),"create material blend state");
            D3D11_DEPTH_STENCIL_DESC z={};z.DepthEnable=TRUE;z.DepthWriteMask=s.zwrite?D3D11_DEPTH_WRITE_MASK_ALL:D3D11_DEPTH_WRITE_MASK_ZERO;z.DepthFunc=s.ztest?D3D11_COMPARISON_LESS_EQUAL:D3D11_COMPARISON_ALWAYS;
            Check(v.device->CreateDepthStencilState(&z,&state.depth),"create material depth state");
        }
        v.context->OMSetBlendState(state.blend,0,0xffffffff);v.context->OMSetDepthStencilState(state.depth,0);
    }
    void DrawSetup()
    {
        if(!material||!geometry)Fail("UI draw without material/geometry");Programs();auto v=View();
        State(*material->state);
        D3D11_VIEWPORT viewport={0,0,float(width),float(height),0,1};v.context->RSSetViewports(1,&viewport);
        const StateSpec& s=material->state->spec;
        // This is the observed legacy reference precision, not a universal
        // D3D9 rule. Keep it confined to current RGBA8 UI targets; float targets
        // use their separate direct alpha > raw_ref/255 contract.
        // A service can bind an offscreen target while the device's borrowed
        // color view remains the backbuffer. Every external OM target bind
        // must call InvalidateBindings; query the actual target once afterward.
        if(!target_format_valid) {
            ID3D11RenderTargetView* bound_target=0;
            v.context->OMGetRenderTargets(1,&bound_target,0);
            if(!bound_target)Fail("UI draw without a bound color target");
            D3D11_RENDER_TARGET_VIEW_DESC target={};bound_target->GetDesc(&target);ReleaseCOM(bound_target);
            const bool rgba8=target.Format==DXGI_FORMAT_R8G8B8A8_UNORM ||
                target.Format==DXGI_FORMAT_B8G8R8A8_UNORM || target.Format==DXGI_FORMAT_B8G8R8X8_UNORM;
            target_alpha_reference_precision=rgba8?4096.f:0.f;target_format_valid=true;
        }
        UIConstants c={{float(width),float(height)},float(alpha_ref),s.atest?1.f:0.f,s.blend,material->program,target_alpha_reference_precision,0};
        v.context->UpdateSubresource(constants,0,0,&c,0,0);
        v.context->VSSetConstantBuffers(0,1,&constants);v.context->PSSetConstantBuffers(0,1,&constants);
        const bool color=geometry->kind==UIColorVertices;
        // Count the actual native bindings; these are not R2 cache-hit counts.
        v.context->VSSetShader(color?vs_color:vs,0,0);++NativeStatisticsDX11().vs;
        v.context->PSSetShader(ps,0,0);++NativeStatisticsDX11().ps;
        v.context->GSSetShader(0,0,0);v.context->HSSetShader(0,0,0);v.context->DSSetShader(0,0,0);
        v.context->IASetInputLayout(color?layout_color:layout);
        unsigned stride=color?20:28,offset=0;v.context->IASetVertexBuffers(0,1,&vertices,&stride,&offset);
        unsigned raster_key=unsigned(cull)*2+(scissor?1:0);
        ID3D11RasterizerState*& raster=rasters[raster_key];
        if(!raster){D3D11_RASTERIZER_DESC d={};d.FillMode=D3D11_FILL_SOLID;d.CullMode=cull==NativeCullNone?D3D11_CULL_NONE:(cull==NativeCullClockwise?D3D11_CULL_FRONT:D3D11_CULL_BACK);d.DepthClipEnable=TRUE;d.ScissorEnable=scissor;Check(v.device->CreateRasterizerState(&d,&raster),"create UI raster state");}
        v.context->RSSetState(raster);
        if(scissor){D3D11_RECT r={scissor_rect.x1,scissor_rect.y1,scissor_rect.x2,scissor_rect.y2};v.context->RSSetScissorRects(1,&r);}
        std::ostringstream key;key<<s.clamp<<s.anisotropic<<':'<<max_anisotropy<<':'<<mip_bias;
        ID3D11SamplerState*& sampler=samplers[key.str()];
        if(!sampler){D3D11_SAMPLER_DESC d={};d.Filter=s.anisotropic?D3D11_FILTER_ANISOTROPIC:D3D11_FILTER_MIN_MAG_MIP_LINEAR;d.AddressU=d.AddressV=d.AddressW=s.clamp?D3D11_TEXTURE_ADDRESS_CLAMP:D3D11_TEXTURE_ADDRESS_WRAP;d.MaxAnisotropy=max_anisotropy;d.MipLODBias=mip_bias;d.ComparisonFunc=D3D11_COMPARISON_NEVER;d.MaxLOD=D3D11_FLOAT32_MAX;Check(v.device->CreateSamplerState(&d,&sampler),"create UI sampler");}
        v.context->PSSetSamplers(0,1,&sampler);
    }
};

NativeRenderResourcesDX11::NativeRenderResourcesDX11(NativeDeviceDX11& d):implementation(new Impl(d)){}
NativeRenderResourcesDX11::~NativeRenderResourcesDX11()
{
    Impl& i=*implementation;i.CancelTextureBatch();
    if(!i.materials.empty()||!i.textures.empty()||i.geometries[0]||i.geometries[1]||i.geometries[2])
    {
        Msg("! Native DX11 resource owners remain at service destruction");
        DumpResources(false);
        FlushLog();
    }
    R_ASSERT2(i.materials.empty()&&i.textures.empty()&&!i.geometries[0]&&!i.geometries[1]&&!i.geometries[2],"native service destroyed before resource owners");
    i.ReleaseGPU();delete implementation;
}
NativeTextureDX11* NativeRenderResourcesDX11::AcquireTexture(LPCSTR name)
{
    R_ASSERT(name&&name[0]);if(!strcmp(name,"null"))return 0;
    Impl& i=*implementation;std::string key=nr::TextureName(name);auto found=i.textures.find(key);
    if(found!=i.textures.end()){
        ++found->second->references;
        if(i.texture_batch){++i.batch_references;if(!found->second->loaded&&!found->second->dds_pending)i.QueueTexture(*found->second);}
        return found->second;
    }
    NativeTextureDX11* t=new NativeTextureDX11;t->name=key;i.textures[key]=t;
    if(Device.b_is_Ready&&i.View().device){
        const bool queued=i.QueueTexture(*t);
        if(!i.deferred_texture_loading&&!queued)i.Load(*t);
    }
    return t;
}
void NativeRenderResourcesDX11::BeginTextureBatch(){implementation->BeginTextureBatch();}
void NativeRenderResourcesDX11::RequireDetailMipmaps(NativeTextureDX11& t)
{
    if(t.detail_mips)return;
    t.detail_mips=true;
    for(auto* frame:t.sequence)RequireDetailMipmaps(*frame);
    if(t.external || !t.view || t.image.faces!=1 || !t.image.mips)return;
    if(((std::max)(t.image.width,t.image.height) >> (t.image.mips-1))<=1)return;
    // An earlier prefetch may already have uploaded the authored mip chain.
    // Rebuild its SRV on next use using the original VFS path and LOD if necessary.
    t.GpuPayload(0);ReleaseCOM(t.view);ReleaseCOM(t.texture);
    implementation->Invalidate();
}
void NativeRenderResourcesDX11::FinishTextureBatch(){implementation->FinishTextureBatch();}
void NativeRenderResourcesDX11::CancelTextureBatch(bool device_reset){implementation->CancelTextureBatch(device_reset);}
void NativeRenderResourcesDX11::SetDeferredTextureLoading(bool enabled)
{implementation->deferred_texture_loading=enabled;}
void NativeRenderResourcesDX11::UploadDeferredTextures()
{
    if(!Device.b_is_Ready)return;
    for(auto& entry:implementation->textures)implementation->Load(*entry.second);
}
void NativeRenderResourcesDX11::RetainTexture(NativeTextureDX11* t){if(t)++t->references;}
void NativeRenderResourcesDX11::ReleaseTexture(NativeTextureDX11*& t)
{
    if(t&&!--t->references){Impl& i=*implementation;i.DetachDDS(*t);i.textures.erase(t->name);for(auto* f:t->sequence)delete f;for(auto& a:i.active)if(a==t)a=0;delete t;}t=0;
}
NativeTextureDescDX11 NativeRenderResourcesDX11::DescribeTexture(NativeTextureDX11& t)
{implementation->Load(t);return implementation->Surface(t).desc;}
ID3D11ShaderResourceView* NativeRenderResourcesDX11::TextureView(NativeTextureDX11& t)
{implementation->Load(t);NativeTextureDX11& s=implementation->Surface(t);implementation->Upload(s);return s.view;}
void NativeRenderResourcesDX11::SetTextureView(NativeTextureDX11& t,ID3D11ShaderResourceView* view)
{
    implementation->CheckGeneration();implementation->DetachDDS(t);
    t.DiscardUploadedPixels();
    t.reload_path.clear();
    t.GpuPayload(0);
    if(view)view->AddRef();ReleaseCOM(t.view);ReleaseCOM(t.texture);t.view=view;t.external=t.loaded=true;t.desc={};
    if(view){ID3D11Resource* r=0;view->GetResource(&r);ID3D11Texture2D* tex=0;Check(r->QueryInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&tex)),"user texture dimensions");D3D11_TEXTURE2D_DESC d;tex->GetDesc(&d);t.desc.width=d.Width;t.desc.height=d.Height;t.desc.mip_count=d.MipLevels;t.desc.cube=(d.MiscFlags&D3D11_RESOURCE_MISC_TEXTURECUBE)!=0;ReleaseCOM(tex);ReleaseCOM(r);}
}
void NativeRenderResourcesDX11::PrepareTexture(NativeTextureDX11& t,unsigned time){implementation->Prepare(t,time);}
std::uint64_t NativeRenderResourcesDX11::TextureSequencePeriodMs(const NativeTextureDX11& t) const
{
    if(t.sequence.size()<2)return 0;
    return std::uint64_t(t.sequence.size())*t.sequence_mspf*(t.sequence_cycle?2u:1u);
}
void NativeRenderResourcesDX11::VideoSync(NativeTextureDX11& t,unsigned time){t.play_time=time;}
void NativeRenderResourcesDX11::VideoPlay(NativeTextureDX11& t,BOOL looped,unsigned time)
{if(t.theora)t.theora->Play(looped,time!=0xffffffff?(t.play_time=time):Device.dwTimeContinual);}
void NativeRenderResourcesDX11::VideoPause(NativeTextureDX11& t,BOOL state){if(t.theora)t.theora->Pause(state);}
void NativeRenderResourcesDX11::VideoStop(NativeTextureDX11& t){if(t.theora)t.theora->Stop();}
BOOL NativeRenderResourcesDX11::VideoIsPlaying(NativeTextureDX11& t){return t.theora?t.theora->IsPlaying():FALSE;}

NativeMaterialDX11* NativeRenderResourcesDX11::AcquireMaterial(LPCSTR shader,LPCSTR textures,LPCSTR constants,LPCSTR matrices)
{
    Impl& i=*implementation;const std::string name=shader?shader:"null";
    const std::string key=name+'\n'+(textures?textures:"$null")+'\n'+(constants?constants:"$null")+'\n'+(matrices?matrices:"$null");
    auto old=i.materials.find(key);if(old!=i.materials.end()){++old->second->references;return old->second;}
    NativeMaterialDX11* m=new NativeMaterialDX11;m->name=name;m->key=key;
    StateSpec state;std::string texture_name;auto list=nr::TextureList(textures);
    string_path script;std::string script_name=name;std::replace(script_name.begin(),script_name.end(),'\\','_');
    if(FS.exist(script,"$game_shaders$",("r2\\"+script_name).c_str(),".s")) {
        const std::string tokens=ScriptTokens(ReadFile(script));
        const std::string prefix="functionnormal(shader,t_base,t_second,t_detail)shader:begin(\"null\",\"";
        const std::string states="\"):fog(false):zb(false,false):blend(true,blend.srcalpha,blend.invsrcalpha)";
        if(tokens==prefix+"yuv2rgb"+states+"shader:sampler(\"s_base\"):texture(t_base)end") {m->program=2;state.anisotropic=true;state.clamp=false;texture_name=list.empty()?"$null":list[0];}
        else if(tokens==prefix+"simple_color"+states+"end")m->program=3;
        else Fail("unsupported startup script program: "+name);
        state.blend=1;state.atest=false;state.alpha=0;m->desc={1,0,false,false,false,false,false,state.clamp};
    } else {
        i.LoadLibrary();auto source=i.library.find(name);
        if(source==i.library.end())Fail("shader not found in library: "+name);
        const nr::Material& source_material=source->second;
        m->desc.screen_set=source_material.class_id=="   TES_S";
        m->desc.blend_mode=source_material.Number("Blending",0);m->desc.alpha_ref=source_material.Number("Alpha ref",32);
        m->desc.z_test=source_material.Number("Z-test",0)!=0;m->desc.z_write=source_material.Number("Z-write",0)!=0;
        m->desc.lighting=source_material.Number("Lighting",0)!=0;m->desc.fog=source_material.Number("Fog",0)!=0;m->desc.clamp=source_material.Number("Texture clamp",1)!=0;
        m->program=m->desc.screen_set?1:0;state.blend=m->desc.blend_mode;state.alpha=std::min<unsigned>(255,m->desc.alpha_ref);
        state.ztest=m->desc.z_test;state.zwrite=m->desc.z_write;state.clamp=m->desc.clamp;
        state.atest=state.blend==1||state.blend==5||state.blend==7||state.blend==8||state.blend==9;if(state.blend==7)state.alpha=0;
        texture_name=source_material.Text("Name","$base0");
        if(texture_name.size()==6&&texture_name.compare(0,5,"$base")==0) {
            unsigned n=unsigned(texture_name[5]-'0');if(n>=list.size())Fail("material base texture missing: "+name);texture_name=list[n];
        }
        if(source_material.Text("Transform","$null")!="$null")m->program=0;
    }
    if(!texture_name.empty())m->textures.push_back(AcquireTexture(texture_name.c_str()));
    // Texture-list identity is canonical independently of material identity.
    for(auto* t:m->textures){m->texture_key+=t?t->name:"<null>";m->texture_key+='\n';}
    const std::string state_key=state.Key();auto& shared=i.states[state_key];
    if(!shared){shared.reset(new NativeState);shared->spec=state;}m->state=shared.get();++m->state->references;
    i.materials[key]=m;return m;
}
void NativeRenderResourcesDX11::RetainMaterial(NativeMaterialDX11* m){if(m)++m->references;}
void NativeRenderResourcesDX11::ReleaseMaterial(NativeMaterialDX11*& m)
{
    if(m&&!--m->references){
        Impl& i=*implementation;if(i.material==m)i.material=0;i.materials.erase(m->key);
        for(auto*& t:m->textures)ReleaseTexture(t);
        NativeState* state=m->state;
        if(!--state->references){
            // R2's SState registry is weak: the last pass releases its state.
            // Do not retain a raw CPU binding identity after that owner dies.
            if(i.bound_state==state)i.bound_state=0;
            i.states.erase(state->spec.Key());
        }
        delete m;
    }
    m=0;
}
NativeMaterialDescDX11 NativeRenderResourcesDX11::DescribeMaterial(const NativeMaterialDX11& m)const{return m.desc;}
NativeTextureDX11* NativeRenderResourcesDX11::MaterialTexture(NativeMaterialDX11& m,unsigned stage)const{return stage<m.textures.size()?m.textures[stage]:0;}
void NativeRenderResourcesDX11::BindMaterial(NativeMaterialDX11& m)
{
    Impl& i=*implementation;i.CheckGeneration();
    if(!m.program||m.desc.lighting||m.desc.fog||m.state->spec.blend>9)Fail("unsupported native UI material Bind: "+m.name);
    i.material=&m;
    if(i.bound_state!=m.state){i.bound_state=m.state;if(m.state->spec.atest)i.alpha_ref=m.state->spec.alpha;}
    if(i.bound_textures!=m.texture_key) {
        i.bound_textures=m.texture_key;
        for(unsigned stage=0;stage<m.textures.size();++stage) {
            NativeTextureDX11* t=m.textures[stage];
            if(i.active[stage]!=t){i.active[stage]=t;if(t){i.Prepare(*t,Device.dwTimeContinual);auto* view=TextureView(*t);i.View().context->PSSetShaderResources(stage,1,&view);}}
        }
        // Literal cache behavior: an empty list leaves stage zero untouched.
        for(unsigned stage=std::max<unsigned>(1,unsigned(m.textures.size()));stage<16&&i.active[stage];++stage){i.active[stage]=0;ID3D11ShaderResourceView* zero=0;i.View().context->PSSetShaderResources(stage,1,&zero);}
    }
}
NativeTextureDX11* NativeRenderResourcesDX11::ActiveTexture(unsigned stage)const{return stage<16?implementation->active[stage]:0;}
NativeUIGeometryDX11* NativeRenderResourcesDX11::AcquireGeometry(UIGeometryKind kind)
{R_ASSERT(unsigned(kind)<3);auto*& g=implementation->geometries[unsigned(kind)];if(g)++g->references;else{g=new NativeUIGeometryDX11;g->kind=kind;}return g;}
void NativeRenderResourcesDX11::RetainGeometry(NativeUIGeometryDX11* g){if(g)++g->references;}
void NativeRenderResourcesDX11::ReleaseGeometry(NativeUIGeometryDX11*& g)
{if(g&&!--g->references){auto& i=*implementation;i.geometries[unsigned(g->kind)]=0;if(i.geometry==g)i.geometry=0;delete g;}g=0;}
unsigned NativeRenderResourcesDX11::GeometryStride(const NativeUIGeometryDX11& g)const{return g.kind==UIColorVertices?20:28;}
void NativeRenderResourcesDX11::BindGeometry(const NativeUIGeometryDX11& g){implementation->geometry=&g;}
void* NativeRenderResourcesDX11::LockVertices(unsigned count,unsigned stride,unsigned& offset)
{
    Impl& i=*implementation;i.CheckGeneration();R_ASSERT(!i.locked_count);R_ASSERT(stride==20||stride==28);
    if(count>std::numeric_limits<unsigned>::max()/stride)Fail("UI vertex stream size overflow");unsigned bytes=count*stride;
    if(!i.vertices||bytes>i.vertex_capacity){ReleaseCOM(i.vertices);i.vertex_capacity=std::max<unsigned>(512*1024,bytes);D3D11_BUFFER_DESC d={};d.ByteWidth=i.vertex_capacity;d.Usage=D3D11_USAGE_DYNAMIC;d.BindFlags=D3D11_BIND_VERTEX_BUFFER;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;Check(i.View().device->CreateBuffer(&d,0,&i.vertices),"create UI stream");}
    D3D11_MAPPED_SUBRESOURCE mapped={};Check(i.View().context->Map(i.vertices,0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"map UI stream");
    i.locked_count=count;i.locked_stride=i.vertex_stride=stride;offset=0;return mapped.pData;
}
void NativeRenderResourcesDX11::UnlockVertices(unsigned count,unsigned stride)
{auto& i=*implementation;R_ASSERT(count<=i.locked_count&&stride==i.locked_stride);i.View().context->Unmap(i.vertices,0);i.locked_count=0;}
void NativeRenderResourcesDX11::Draw(IUIRender::Primitive type,unsigned offset,unsigned count)
{
    auto& i=*implementation;i.DrawSetup();auto v=i.View();
    if(type==IUIRender::TriangleFan) {
        if(count>std::numeric_limits<unsigned>::max()/12)Fail("triangle fan index overflow");
        if(!count){auto& s=NativeStatisticsDX11();++s.calls;return;}
        std::vector<unsigned> indices(size_t(count)*3);
        for(unsigned n=0;n<count;++n){indices[n*3]=0;indices[n*3+1]=n+1;indices[n*3+2]=n+2;}
        unsigned bytes=unsigned(indices.size()*4);
        if(bytes>i.fan_capacity){ReleaseCOM(i.fan_indices);i.fan_capacity=bytes;D3D11_BUFFER_DESC d={};d.ByteWidth=bytes;d.Usage=D3D11_USAGE_DYNAMIC;d.BindFlags=D3D11_BIND_INDEX_BUFFER;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;Check(v.device->CreateBuffer(&d,0,&i.fan_indices),"create fan indices");}
        D3D11_MAPPED_SUBRESOURCE mapped={};Check(v.context->Map(i.fan_indices,0,D3D11_MAP_WRITE_DISCARD,0,&mapped),"map fan indices");memcpy(mapped.pData,indices.data(),bytes);v.context->Unmap(i.fan_indices,0);
        v.context->IASetIndexBuffer(i.fan_indices,DXGI_FORMAT_R32_UINT,0);v.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);v.context->DrawIndexed(count*3,0,offset);
    } else {
        unsigned vertices=type==IUIRender::TriangleList?count*3:(type==IUIRender::LineList?count*2:count+1);
        v.context->IASetPrimitiveTopology(type==IUIRender::TriangleList?D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST:(type==IUIRender::LineList?D3D11_PRIMITIVE_TOPOLOGY_LINELIST:D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP));v.context->Draw(vertices,offset);
    }
    auto& stats=NativeStatisticsDX11();++stats.calls;stats.verts+=3*count;stats.polys+=count;
}
void NativeRenderResourcesDX11::DrawTriangleStrip(unsigned offset,unsigned count)
{auto& i=*implementation;i.DrawSetup();i.View().context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);i.View().context->Draw(count+2,offset);auto& s=NativeStatisticsDX11();++s.calls;s.verts+=3*count;s.polys+=count;}
void NativeRenderResourcesDX11::DrawIndexed(IUIRender::Primitive type,unsigned offset,unsigned start_vertex,unsigned vertices,unsigned start_index,unsigned count)
{
    auto& i=*implementation;i.DrawSetup();R_ASSERT(i.geometry->kind==UITextureQuadVertices);
    if(type!=IUIRender::TriangleList)Fail("unsupported source quad indexed topology");
    R_ASSERT(start_index+count*3<=4096*6);(void)start_vertex;
    auto v=i.View();v.context->IASetIndexBuffer(i.quad_indices,DXGI_FORMAT_R16_UINT,0);v.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);v.context->DrawIndexed(count*3,start_index,offset);
    auto& s=NativeStatisticsDX11();++s.calls;s.verts+=vertices;s.polys+=count;
}
void NativeRenderResourcesDX11::BeginFrame(unsigned w,unsigned h)
{auto& i=*implementation;i.CheckGeneration();i.width=w;i.height=h;i.Invalidate();}
void NativeRenderResourcesDX11::ClearTarget(unsigned argb)
{auto v=implementation->View();float c[]={float((argb>>16)&255)/255,float((argb>>8)&255)/255,float(argb&255)/255,float(argb>>24)/255};v.context->ClearRenderTargetView(v.color,c);}
void NativeRenderResourcesDX11::ClearRectangle(const Irect& rect,unsigned argb)
{
    auto& i=*implementation;i.CheckGeneration();auto v=i.View();
    float c[]={float((argb>>16)&255)/255,float((argb>>8)&255)/255,float(argb&255)/255,float(argb>>24)/255};
    ID3D11DeviceContext1* context1=0;
    if(SUCCEEDED(v.context->QueryInterface(__uuidof(ID3D11DeviceContext1),reinterpret_cast<void**>(&context1)))) {
        D3D11_RECT r={rect.x1,rect.y1,rect.x2,rect.y2};context1->ClearView(v.color,c,&r,1);context1->Release();return;
    }
    // D3D11.0 fallback copies constant texels without changing any bound state.
    ID3D11Resource* target=0;v.color->GetResource(&target);ID3D11Texture2D* target2d=0;
    Check(target->QueryInterface(__uuidof(ID3D11Texture2D),reinterpret_cast<void**>(&target2d)),"console clear target");
    D3D11_TEXTURE2D_DESC d;target2d->GetDesc(&d);ReleaseCOM(target2d);
    int x1=std::max(0,rect.x1),y1=std::max(0,rect.y1),x2=std::min(int(d.Width),rect.x2),y2=std::min(int(d.Height),rect.y2);
    if(x2<=x1||y2<=y1){ReleaseCOM(target);return;}
    unsigned w=unsigned(x2-x1),h=unsigned(y2-y1);
    if(!i.clear_texture||i.clear_width!=w||i.clear_height!=h||i.clear_color!=argb||i.clear_format!=d.Format) {
        ReleaseCOM(i.clear_texture);i.clear_width=w;i.clear_height=h;i.clear_color=argb;i.clear_format=d.Format;
        unsigned pixel=argb;
        if(d.Format==DXGI_FORMAT_R8G8B8A8_UNORM)pixel=(argb&0xff00ff00)|((argb&0xff)<<16)|((argb>>16)&0xff);
        else if(d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)Fail("unsupported console clear target format");
        std::vector<unsigned> pixels(size_t(w)*h,pixel);d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=1;
        d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=d.CPUAccessFlags=d.MiscFlags=0;
        D3D11_SUBRESOURCE_DATA data={};data.pSysMem=pixels.data();data.SysMemPitch=w*4;
        Check(v.device->CreateTexture2D(&d,&data,&i.clear_texture),"create console clear surface");
    }
    v.context->CopySubresourceRegion(target,0,x1,y1,0,i.clear_texture,0,0);ReleaseCOM(target);
}
void NativeRenderResourcesDX11::InvalidateBindings(){implementation->Invalidate();}
void NativeRenderResourcesDX11::SetAlphaRef(unsigned value){implementation->alpha_ref=value;}
void NativeRenderResourcesDX11::SetScissor(const Irect* r){implementation->scissor=r!=0;if(r)implementation->scissor_rect=*r;}
void NativeRenderResourcesDX11::SetCullMode(NativeCullModeDX11 mode){implementation->cull=mode;}
void NativeRenderResourcesDX11::SetSamplerGlobals(unsigned a,float b){implementation->max_anisotropy=a;implementation->mip_bias=b;}
void NativeRenderResourcesDX11::GetSamplerGlobals(unsigned& a,float& b)const{a=implementation->max_anisotropy;b=implementation->mip_bias;}
void NativeRenderResourcesDX11::ApplyAnisotropy(unsigned a){implementation->max_anisotropy=a;}
void NativeRenderResourcesDX11::ApplyMipBias(float b){implementation->mip_bias=b;}
unsigned NativeRenderResourcesDX11::TextureMemoryBytes()const{unsigned n=0;for(auto& t:implementation->textures)n+=t.second->source_memory_bytes;return n;}
void NativeRenderResourcesDX11::GetSourceMemoryUsage(unsigned& base_bytes,unsigned& base_count,
    unsigned& lightmap_bytes,unsigned& lightmap_count)const
{
    base_bytes=base_count=lightmap_bytes=lightmap_count=0;
    for(const auto& entry:implementation->textures){
        if(strstr(entry.first.c_str(),"lmap")){++lightmap_count;lightmap_bytes+=entry.second->source_memory_bytes;}
        else{++base_count;base_bytes+=entry.second->source_memory_bytes;}
    }
}
unsigned NativeRenderResourcesDX11::TextureCount()const{return unsigned(implementation->textures.size());}
void NativeRenderResourcesDX11::DumpResources(bool brief)const
{
    const Impl& i=*implementation;
    Msg("Native DX11 resources: textures=%u bytes=%u materials=%u",unsigned(i.textures.size()),TextureMemoryBytes(),unsigned(i.materials.size()));
    if(brief)return;
    for(const auto& t:i.textures)
        Msg("  %s: %ux%u %u bytes refs=%u",t.first.c_str(),t.second->desc.width,t.second->desc.height,t.second->source_memory_bytes,t.second->references);
    for(const auto& entry:i.materials)
    {
        const NativeMaterialDX11& material=*entry.second;
        Msg("  material '%s': refs=%u texture_key='%s' key='%s'",material.name.c_str(),material.references,material.texture_key.c_str(),entry.first.c_str());
        for(unsigned slot=0;slot<unsigned(material.textures.size());++slot)
        {
            const NativeTextureDX11* texture=material.textures[slot];
            Msg("    texture[%u]='%s' refs=%u",slot,texture?texture->name.c_str():"<null>",texture?texture->references:0);
        }
    }
    for(unsigned slot=0;slot<3;++slot)
        if(i.geometries[slot])Msg("  geometry[%u]: kind=%u refs=%u",slot,unsigned(i.geometries[slot]->kind),i.geometries[slot]->references);
}
void NativeRenderResourcesDX11::ResetDeviceResources(){implementation->CheckGeneration();implementation->Invalidate();}
