#include "stdafx.h"
#include "NativeWorldSpritesDX11.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"

namespace
{
NativeWorldVertexLayoutDX11 SpriteLayout()
{
    static const NativeWorldVertexElementDX11 e[]={
        {0,NativeWorldVertexTypeDX11::Float3,NativeWorldSemanticDX11::Position,0},
        {12,NativeWorldVertexTypeDX11::ColorBGRA8,NativeWorldSemanticDX11::Color,0},
        {16,NativeWorldVertexTypeDX11::Float2,NativeWorldSemanticDX11::Texcoord,0}};
    return {e,3,24};
}
}
struct NativeWorldSpritesDX11::Impl
{
    NativeWorldDrawContextDX11& draw;
    INativeWorldSpritesHost& host;
    NativeWorldVertexBufferDX11* vertices=nullptr;
    NativeWorldIndexBufferDX11* indices=nullptr;
    native_model::VertexBuffer layout;
    u32 references=0;
    bool locked=false;
    Impl(NativeWorldDrawContextDX11& d,INativeWorldSpritesHost& h):draw(d),host(h)
    {
        static_assert(sizeof(EnvironmentEffectVertex)==24,"literal FVF LIT stride");
        layout.stride=24;
        layout.declaration={{0,0,native_model::VertexType::Float3,0,native_model::Semantic::Position,0},
            {0,12,native_model::VertexType::ColorBGRA8,0,native_model::Semantic::Color,0},
            {0,16,native_model::VertexType::Float2,0,native_model::Semantic::Texcoord,0}};
    }
    void Check(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),draw.GPU().LastDiagnostic());}
    EnvironmentEffectVertex* Lock(u32 count,u32& offset)
    {
        R_ASSERT(vertices&&!locked);void* mapped=nullptr;
        Check(draw.VertexStream().Lock(count,24,offset,mapped));locked=true;
        return static_cast<EnvironmentEffectVertex*>(mapped);
    }
    void Unlock(u32 count)
    {R_ASSERT(locked);Check(draw.VertexStream().Unlock(count,24));locked=false;}
    void Render(const EffectShaderRef& shader,u32 offset,u32 count,bool strip,bool cull_none)
    {
        R_ASSERT(vertices&&indices&&!locked&&count>=3);
        const auto& material=host.SpriteMaterial(shader);
        const auto compiles=draw.GPU().ReadSubmissionStats().shader_compiles;
        auto target=host.SpriteTarget();if(cull_none)target.cull=1;
        R_ASSERT(!draw.Active());draw.BeginSurface(target,Device.mView,Device.mProject);
        host.SpriteWorldIdentity();
        NativeWorldDrawDX11 command={};std::string error;
        HRESULT hr=draw.PrepareExternal(layout,*vertices,material,command,error);
        if(SUCCEEDED(hr)){
            command.indices=indices;command.base_vertex=s32(offset);command.first_index=0;
            command.index_count=strip?count:count/4*6;
            hr=strip?draw.GPU().DrawTriangleStrip(command):draw.GPU().Draw(command);
        }
        draw.EndSurface();
        if(cull_none)Check(draw.GPU().RestoreSourceCull(3));
        R_ASSERT2(SUCCEEDED(hr),error.empty()?draw.GPU().LastDiagnostic():error.c_str());
        R_ASSERT2(compiles==draw.GPU().ReadSubmissionStats().shader_compiles,
            "World sprite material must be prepared at resource creation, before frame submit");
        auto& statistics=NativeStatisticsDX11();++statistics.calls;
        statistics.verts+=count;statistics.polys+=strip?count-2:count/2;
    }
    struct Geometry : IWorldSpriteRender
    {
        Impl& owner;
        explicit Geometry(Impl& o):owner(o){++owner.references;}
        ~Geometry(){--owner.references;}
        void Release() override {Geometry* self=this;xr_delete(self);}
        EnvironmentEffectVertex* Lock(u32 n,u32& o) override{return owner.Lock(n,o);}
        void Unlock(u32 n) override{owner.Unlock(n);}
        void Render(const EffectShaderRef& s,u32 o,u32 n,bool strip,bool cull) override
        {owner.Render(s,o,n,strip,cull);}
    };
};
NativeWorldSpritesDX11::NativeWorldSpritesDX11(NativeWorldDrawContextDX11& d,INativeWorldSpritesHost& h):impl_(new Impl(d,h)){}
NativeWorldSpritesDX11::~NativeWorldSpritesDX11()
{R_ASSERT(!impl_->references);ResetBegin();impl_->draw.GPU().DestroyIndexBuffer(impl_->indices);delete impl_;}
void NativeWorldSpritesDX11::Create()
{
    R_ASSERT(!impl_->indices);ResetEnd();
    xr_vector<u16> indices(4096*6);u32 cursor=0,base=0;
    for(u32 i=0;i<4096;++i){indices[cursor++]=u16(base);indices[cursor++]=u16(base+1);
        indices[cursor++]=u16(base+2);indices[cursor++]=u16(base+3);
        indices[cursor++]=u16(base+2);indices[cursor++]=u16(base+1);base+=4;}
    impl_->Check(impl_->draw.GPU().CreateIndexBuffer(indices.data(),u32(indices.size()),impl_->indices));
}
void NativeWorldSpritesDX11::ResetBegin()
{R_ASSERT(!impl_->locked);impl_->draw.VertexStream().ReleaseView(impl_->vertices);}
void NativeWorldSpritesDX11::ResetEnd()
{R_ASSERT(!impl_->vertices);impl_->Check(impl_->draw.VertexStream().CreateView(SpriteLayout(),impl_->vertices));}
void NativeWorldSpritesDX11::BeforeMaterialClear()
{R_ASSERT(!impl_->references&&!impl_->locked);}
void NativeWorldSpritesDX11::Prepare(const EffectShaderRef& shader)
{
    R_ASSERT(impl_->vertices);const auto& pass=impl_->host.SpriteMaterial(shader);
    std::string error;const HRESULT hr=impl_->draw.PrepareExternalSources(impl_->layout,*impl_->vertices,pass,error);
    R_ASSERT2(SUCCEEDED(hr),error.c_str());
}
IWorldSpriteRender* NativeWorldSpritesDX11::CreateGeometry()
{R_ASSERT(impl_->vertices&&impl_->indices);return new Impl::Geometry(*impl_);}
