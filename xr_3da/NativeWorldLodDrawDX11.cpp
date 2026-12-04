// Compile without PCH, with /EHsc. Engine-only reads live in the bridge TU.
#include "NativeCPUAllocation.h"
#include "NativeWorldLodDrawDX11.h"
#include "NativeSceneLod.h"
#include "NativeWorldVertexStreamDX11.h"
#include "NativeRainMath.h"
#include <cstring>
#include <exception>
#include <limits>
#include <new>
#include <vector>

using u32=std::uint32_t;using u16=std::uint16_t;using s32=std::int32_t;
NativeWorldLodDrawDX11::Source::Item NativeWorldLodDrawDX11::Source::Queue::operator[](std::size_t i) const
{Item item;std::memcpy(&item,data+i*sizeof(Item),sizeof(Item));return item;}

struct NativeWorldLodDrawDX11::Impl
{
    static const u32 QuadCount=4*1024;
    struct Failure {HRESULT result;};
    NativeWorldGeometryDX11& geometry;
    NativeWorldVertexStreamDX11& stream;
    NativeWorldVertexBufferDX11* view=nullptr;
    NativeWorldIndexBufferDX11* indices=nullptr;
    native_scene::LodRenderer builder;
    Source* source=nullptr;
    INativeWorldLodDrawContextDX11* context=nullptr;
    NativeWorldDrawDX11 draw={};
    std::string diagnostic;
    const char* exception_diagnostic=nullptr;
    u32 mapped_count=0;
    bool rendering=false,rain_classification=false;
    std::vector<u32> quad_rain_flags;std::size_t quad_rain_cursor=0;
    Impl(NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& s):geometry(g),stream(s) {}
    void Check(HRESULT result,const char* fallback)
    {
        if(SUCCEEDED(result))return;
        if(diagnostic.empty()) {
            const char* detail=geometry.LastDiagnostic();
            diagnostic=detail&&*detail?detail:fallback;
        }
        throw Failure{result};
    }
    void Require(bool valid,const char* message)
    {if(!valid){diagnostic=message;throw Failure{E_INVALIDARG};}}
    native_scene::LodView ReadLod(native_scene::VisualId id)
    {
        native_scene::LodView result={};
        const char* detail=nullptr;
        const HRESULT hr=source->read_lod(source->owner,id,result,detail);
        if(FAILED(hr)&&detail)diagnostic=detail;
        Check(hr,"FLOD source visual read failed");
        if(rain_classification){
            const auto& c=result.sphere.center;const auto& eye=source->camera;
            const float x=c.x-eye.x,y=c.y-eye.y,z=c.z-eye.z;
            // Source shifts billboards .5 radius toward the camera; account for
            // that plus their full bound and a small virtual-height margin.
            const float reach=native_rain::FadeEnd+1.5f*result.sphere.radius+1.f;
            const u32 flags=x*x+y*y+z*z<=reach*reach?context->RainSurfaceFlags(id)&16u:0u;
            quad_rain_flags.push_back(flags);
        }
        return result;
    }
    native_scene::ElementId Element(native_scene::VisualId id,u32 slot)
    {return context->Element(id,slot);}
    int Floor(float value){return source->floor(value);}
    native_scene::LodVertexGPU* LockVertices(u32 count,u32 stride,u32& offset)
    {
        Require(stride==sizeof(native_scene::LodVertexGPU),"FLOD stream must preserve the source 76-byte layout");
        void* data=nullptr;Check(stream.Lock(count,stride,offset,data),"FLOD vertex stream Lock failed");
        mapped_count=count;quad_rain_flags.clear();quad_rain_cursor=0;
        rain_classification=geometry.RainClassificationEnabled();
        if(rain_classification)quad_rain_flags.reserve(count/4);
        return static_cast<native_scene::LodVertexGPU*>(data);
    }
    void UnlockVertices(u32 count,u32 stride)
    {Check(stream.Unlock(count,stride),"FLOD vertex stream Unlock failed");mapped_count=0;}
    void WorldIdentity(){context->WorldIdentity();}
    void BindElement(native_scene::ElementId element)
    {
        draw=NativeWorldDrawDX11{};diagnostic.clear();
        Check(context->Prepare(element,*view,draw,diagnostic),"FLOD material pass preparation failed");
        Require(draw.program&&draw.constants,"FLOD pass preparation must provide its actual program/constants");
    }
    void BindGeometry(native_scene::VisualId)
    {
        // Every source FLOD geom uses the same declaration, Vertex stream and
        // QuadIB. First-visual selection is preserved by the CPU builder.
        draw.vertices=view;draw.indices=indices;
        draw.bone_rows=nullptr;draw.bone_row_count=0;
    }
    void Draw(u32 offset,u32 count,u32 primitives)
    {
        // Source has 4096 quads in the common IB. This is a per-group limit,
        // not a queue-size cap; the whole queue was already locked at once.
        Require(count%4==0&&count/4<=QuadCount&&primitives==count/2,
                "FLOD group exceeds the source common quad index buffer");
        Require(offset<=u32((std::numeric_limits<s32>::max)()),"FLOD base vertex is outside the native draw API");
        if(!rain_classification){
            draw.base_vertex=s32(offset);draw.first_index=0;draw.index_count=primitives*3;
            source->draw_statistics(count,primitives);
            Check(geometry.Draw(draw),"FLOD native draw failed");return;
        }
        const std::size_t quads=count/4;
        Require(quad_rain_cursor+quads<=quad_rain_flags.size(),"FLOD rain metadata differs from source quad order");
        // Preserve the source ordered stream/material groups. Split only adjacent
        // rain classes inside this existing group; distant/rain-off groups remain one draw.
        std::size_t begin=0;
        while(begin<quads){
            const u32 flags=quad_rain_flags[quad_rain_cursor+begin];
            std::size_t end=begin+1;while(end<quads&&quad_rain_flags[quad_rain_cursor+end]==flags)++end;
            const u32 vertices=u32(end-begin)*4,triangles=u32(end-begin)*2;
            Require(offset+u32(begin)*4<=u32((std::numeric_limits<s32>::max)()),"FLOD split base vertex overflows");
            draw.base_vertex=s32(offset+u32(begin)*4);draw.first_index=0;draw.index_count=triangles*3;draw.rain_surface_flags=flags;
            source->draw_statistics(vertices,triangles);
            Check(geometry.Draw(draw),"FLOD classified native draw failed");begin=end;
        }
        quad_rain_cursor+=quads;
    }
    void AddLodVertices(u32 count){source->lod_statistics(count);}
    void ClearLods(){source->clear_lods(source->owner);}
    void AbortMapping() noexcept
    {
        if(mapped_count){stream.Unlock(0,sizeof(native_scene::LodVertexGPU));mapped_count=0;}
        // A failed draw has no successful source drain. Preserve scene's queue;
        // discard only this adapter's incomplete temporary traversal/groups.
        builder=native_scene::LodRenderer();draw=NativeWorldDrawDX11{};quad_rain_flags.clear();quad_rain_cursor=0;
    }
    // This guard and every builder allocation unwind inside the /EHsc TU.
    // No exception crosses the engine bridge or leaves borrowed owners attached.
    struct RenderScope
    {
        Impl& p;bool complete=false;
        RenderScope(Impl& impl,Source& src,INativeWorldLodDrawContextDX11& ctx):p(impl)
        {p.source=&src;p.context=&ctx;p.rendering=true;}
        ~RenderScope() noexcept
        {
            if(!complete)p.AbortMapping();
            p.rendering=false;p.source=nullptr;p.context=nullptr;p.draw=NativeWorldDrawDX11{};
            p.quad_rain_flags.clear();p.quad_rain_cursor=0;p.rain_classification=false;
        }
    };
};

NativeWorldLodDrawDX11::NativeWorldLodDrawDX11(NativeWorldGeometryDX11& geometry,NativeWorldVertexStreamDX11& ring):impl_(new Impl(geometry,ring)) {}
NativeWorldLodDrawDX11::~NativeWorldLodDrawDX11(){Destroy();delete impl_;}
HRESULT NativeWorldLodDrawDX11::Create()
{
    auto& p=*impl_;p.diagnostic.clear();p.exception_diagnostic=nullptr;
    if(p.rendering||p.indices||p.view){p.exception_diagnostic="FLOD resources are already created or active";return E_UNEXPECTED;}
    HRESULT hr=S_OK;
    try {
        hr=p.stream.CreateView(NativeWorldLodLayoutDX11(),p.view);
        if(FAILED(hr)){p.diagnostic="FLOD shared stream layout view creation failed";return hr;}
        std::vector<u16> indices;indices.resize(Impl::QuadCount*6);
        for(u32 i=0;i<Impl::QuadCount;++i) {
            const u32 v=i*4,n=i*6;
            indices[n+0]=u16(v+0);indices[n+1]=u16(v+1);indices[n+2]=u16(v+2);
            indices[n+3]=u16(v+3);indices[n+4]=u16(v+2);indices[n+5]=u16(v+1);
        }
        hr=p.geometry.CreateIndexBuffer(indices.data(),u32(indices.size()),p.indices);
    }catch(const std::bad_alloc&){hr=E_OUTOFMEMORY;p.exception_diagnostic="FLOD resource CPU allocation failed";}
    catch(...){hr=E_FAIL;p.exception_diagnostic="FLOD resource callback raised an exception";}
    if(FAILED(hr)){
        if(!p.exception_diagnostic)p.exception_diagnostic="FLOD common quad index buffer creation failed";
        p.geometry.DestroyIndexBuffer(p.indices);p.stream.ReleaseView(p.view);
    }
    return hr;
}
void NativeWorldLodDrawDX11::Destroy()
{
    auto& p=*impl_;if(p.rendering)std::terminate(); // Invalid owner lifetime, like source R_ASSERT.
    p.geometry.DestroyIndexBuffer(p.indices);p.stream.ReleaseView(p.view);
    p.builder=native_scene::LodRenderer();p.draw=NativeWorldDrawDX11{};p.mapped_count=0;
    p.quad_rain_flags.clear();p.quad_rain_cursor=0;p.rain_classification=false;
}
void NativeWorldLodDrawDX11::ResetBegin(){Destroy();}
HRESULT NativeWorldLodDrawDX11::ResetEnd(){return Create();}
NativeWorldVertexBufferDX11* NativeWorldLodDrawDX11::BorrowedVertexBuffer() const
{return impl_->view;}
HRESULT NativeWorldLodDrawDX11::RenderSource(Source& source,INativeWorldLodDrawContextDX11& context,bool setup_zb,bool clear)
{
    auto& p=*impl_;
    if(p.rendering){p.exception_diagnostic="Recursive FLOD Render is unsupported";return E_UNEXPECTED;}
    p.diagnostic.clear();p.exception_diagnostic=nullptr;
    if(!p.indices||!p.view||!p.stream.BorrowedBuffer()){p.exception_diagnostic="FLOD resources have not been created";return E_UNEXPECTED;}
    const auto& queue=source.queue;
    if(queue.size()>(std::numeric_limits<u32>::max)()/4u){p.exception_diagnostic="FLOD vertex count overflows the source stream API";return E_INVALIDARG;}
    Impl::RenderScope scope(p,source,context);
    try {
        p.builder.Render(queue,p,source.camera,source.lod_a,source.lod_b,setup_zb,clear);
        scope.complete=true;return S_OK;
    }catch(const Impl::Failure& failure){return failure.result;}
    catch(const std::bad_alloc&){p.exception_diagnostic="FLOD temporary CPU allocation failed";return E_OUTOFMEMORY;}
    catch(...){p.exception_diagnostic="FLOD source/material callback raised an exception";return E_FAIL;}
}
const char* NativeWorldLodDrawDX11::LastDiagnostic() const
{return impl_->exception_diagnostic?impl_->exception_diagnostic:impl_->diagnostic.c_str();}
