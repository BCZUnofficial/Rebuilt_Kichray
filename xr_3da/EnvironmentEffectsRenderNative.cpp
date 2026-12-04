#include "stdafx.h"
#include "EnvironmentEffectsRenderNative.h"
#include "EnvironmentRenderNative.h"
#include "NativeEnvironmentSupport.h"
#include "NativeViewTorchBeam.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include "xr_efflensflare.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
#include "xrRender/xrStripify.h"
#include <memory>

// Frozen SoC hardware baseline: installed-r2-session.log:164, recognized 24.
// D3D11 exposes no equivalent VCACHE query. This is not a driver capability.
unsigned NativeDetailVertexCacheSizeDX11() { return 24; }

class NativeDetailModelDX11
{
public:
    struct Vertex { Fvector P; float u,v; };
    NativeMaterialDX11* material;
    Fsphere sphere;
    Fbox box;
    u32 flags;
    float minimum_scale,maximum_scale;
    xr_vector<Vertex> vertices;
    xr_vector<u16> indices;

    explicit NativeDetailModelDX11(IReader* reader) : material(0)
    {
        string256 shader,texture;
        reader->r_stringZ(shader,sizeof(shader)); reader->r_stringZ(texture,sizeof(texture));
        material=NativeResourcesDX11().AcquireMaterial(shader,texture);
        flags=reader->r_u32(); minimum_scale=reader->r_float(); maximum_scale=reader->r_float();
        const u32 vertex_count=reader->r_u32(),index_count=reader->r_u32();
        R_ASSERT(0==(index_count%3));
        vertices.resize(vertex_count); indices.resize(index_count);
        R_ASSERT(u64(vertex_count)*sizeof(Vertex)<=reader->elapsed());
        if(vertex_count) reader->r(&vertices.front(),vertex_count*sizeof(Vertex));
        R_ASSERT(u64(index_count)*sizeof(u16)<=reader->elapsed());
        if(index_count) reader->r(&indices.front(),index_count*sizeof(u16));
        box.invalidate();
        for(u32 i=0;i<vertex_count;++i) box.modify(vertices[i].P);
        box.getsphere(sphere.P,sphere.R);
        Optimize();
    }
    ~NativeDetailModelDX11() { NativeResourcesDX11().ReleaseMaterial(material); }
    void Optimize()
    {
        if(indices.empty()) return;
        xr_vector<u16> reordered,permutation;
        const int cache=NativeDetailVertexCacheSizeDX11();
        reordered.assign(indices.begin(),indices.end()); permutation.resize(vertices.size());
        const int old_cost=xrSimulate(reordered,cache);
        xrStripify(reordered,permutation,cache,0);
        const int new_cost=xrSimulate(reordered,cache);
        if(new_cost<old_cost)
        {
            indices=reordered;
            const xr_vector<Vertex> original(vertices);
            for(u32 i=0;i<vertices.size();++i) vertices[i]=original[permutation[i]];
        }
    }
    template<class VertexOut>
    void Transfer(Fmatrix& transform,VertexOut* destination,u32 color,u16* out,
        u32 offset,float du=0,float dv=0,bool shifted=false) const
    {
        for(u32 i=0;i<vertices.size();++i)
        {
            transform.transform_tiny(destination[i].p,vertices[i].P);
            destination[i].color=color;
            destination[i].t.x=shifted?vertices[i].u+du:vertices[i].u;
            destination[i].t.y=shifted?vertices[i].v+dv:vertices[i].v;
        }
        VERIFY(offset<65535);
        // Preserve the source packed pair addition, including its carry behavior.
        const u32 item=(offset<<16)|offset;
        const u32 count=u32(indices.size())/2;
        const u32* src=reinterpret_cast<const u32*>(indices.data());
        u32* dst=reinterpret_cast<u32*>(out);
        for(u32 i=0;i<count;++i) dst[i]=src[i]+item;
        if(indices.size()&1) out[indices.size()-1]=u16(indices.back()+u16(offset));
    }
};

namespace
{
struct RainSplashVertex : EnvironmentEffectVertex
{
    Fvector contact;
};
static_assert(sizeof(RainSplashVertex)==36 && offsetof(RainSplashVertex,contact)==24,"rain splash layout");
using NativeEffect=NativeEnvironmentGPU::Effect;

void QuadIndices(xr_vector<u16>& indices,u32 vertices)
{
    R_ASSERT(vertices%4==0 && vertices<=65536);
    indices.resize(vertices/4*6);
    for(u32 i=0;i<vertices/4;++i)
    {
        u16* d=&indices[i*6]; const u16 base=u16(i*4);
        // R_Backend_Runtime::CreateQuadIB source order.
        d[0]=base; d[1]=base+1; d[2]=base+2;
        d[3]=base+3; d[4]=base+2; d[5]=base+1;
    }
}
NativeEnvironmentFrameDX11 RainEffectFrame()
{
    NativeEnvironmentFrameDX11 frame = NativeEnvironmentFrame(Fidentity);
    const auto& env = g_pGamePersistent->Environment().CurrentEnv;
    auto& rain = frame.rain;
    CopyMemory(rain.eye_position, &Device.vCameraPosition, 3 * sizeof(float));
    rain.sky[0] = 0.72f * env.sky_color.x + 0.28f * env.hemi_color.x;
    rain.sky[1] = 0.72f * env.sky_color.y + 0.28f * env.hemi_color.y;
    rain.sky[2] = 0.72f * env.sky_color.z + 0.28f * env.hemi_color.z;
    rain.sun_direction[0] = -env.sun_dir.x;
    rain.sun_direction[1] = -env.sun_dir.y;
    rain.sun_direction[2] = -env.sun_dir.z;
    CopyMemory(rain.sun_color, &env.sun_color, 3 * sizeof(float));
    NativeViewTorchBeam(rain.torch_position_range,rain.torch_direction_cos,rain.torch_color);
    return frame;
}

void DrawEffect(NativeEnvironmentGPU& gpu,NativeMaterialDX11* material,const void* vertices,
    u32 vertex_count,const u16* indices,u32 index_count,bool cull_none,NativeEffect effect=NativeEffect::Standard)
{
    R_ASSERT2(material,"native effect material unavailable");
    NativeRenderResourcesDX11& resources=NativeResourcesDX11();
    const NativeMaterialDescDX11 desc=resources.DescribeMaterial(*material);
    R_ASSERT2(desc.screen_set,"native environment effect requires authored ScreenSET program");
    R_ASSERT2(!desc.lighting,"native environment effect lighting requires source normal/light inputs");
    NativeEnvironmentStateDX11 state;
    state.blend_mode=desc.blend_mode; state.alpha_ref=desc.alpha_ref;
    state.z_test=desc.z_test; state.z_write=desc.z_write; state.clamp=desc.clamp;
    state.fog=desc.fog; state.cull_none=cull_none;
    resources.GetSamplerGlobals(state.max_anisotropy,state.mip_bias);
    auto texture=NativeEnvironmentTextureView(resources.MaterialTexture(*material,0),"native effect base texture unavailable");
    resources.InvalidateBindings();
    const auto frame = effect==NativeEffect::LitRainStreak ? RainEffectFrame() : NativeEnvironmentFrame(Fidentity);
    const HRESULT hr=gpu.DrawEffect(frame,state,vertices,vertex_count,indices,index_count,texture,effect);
    resources.InvalidateBindings();
    NativeEnvironmentCheck(hr,"draw authored ScreenSET effect",gpu);
    NativeEnvironmentCount(vertex_count,index_count);
}
}

EffectShaderNative::EffectShaderNative(LPCSTR name,LPCSTR texture) : references(1),material(NativeResourcesDX11().AcquireMaterial(name,texture)) {}
EffectShaderNative::~EffectShaderNative() { NativeResourcesDX11().ReleaseMaterial(material); }
void EffectShaderNative::AddRef() { ++references; NativeResourcesDX11().RetainMaterial(material); }
void EffectShaderNative::Release()
{
    if(--references)
    {
        NativeMaterialDX11* reference=material; NativeResourcesDX11().ReleaseMaterial(reference);
    }
    else { EffectShaderNative* self=this; xr_delete(self); }
}
bool EffectShaderNative::IsValid() const { return material!=0; }

struct RainRenderNative::Impl
{
    NativeMaterialDX11* rain;
    NativeDetailModelDX11* drop;
    std::unique_ptr<NativeEnvironmentGPU> gpu;
    xr_vector<EnvironmentEffectVertex> rain_vertices;
    xr_vector<RainSplashVertex> drop_vertices;
    xr_vector<u16> rain_indices,drop_indices;
    u32 vertex_capacity,index_capacity,vertex_cursor,index_cursor;
    Impl() : rain(0),drop(0),vertex_capacity(0),index_capacity(0),vertex_cursor(0),index_cursor(0) {}
    ~Impl() { xr_delete(drop); gpu.reset(); NativeResourcesDX11().ReleaseMaterial(rain); }
    void LockDrops()
    {
        drop_vertices.resize(vertex_capacity); drop_indices.resize(index_capacity);
        vertex_cursor=index_cursor=0;
    }
};
RainRenderNative::RainRenderNative() : impl(xr_new<Impl>()) {}
RainRenderNative::~RainRenderNative() { xr_delete(impl); }
void RainRenderNative::Release() { RainRenderNative* self=this; xr_delete(self); }
void RainRenderNative::Initialize(IReader* model)
{
    impl->drop=xr_new<NativeDetailModelDX11>(model);
    impl->rain=NativeResourcesDX11().AcquireMaterial("effects\\rain","fx\\fx_rain");
    impl->gpu.reset(new NativeEnvironmentGPU(NativeDevice()));
    NativeEnvironmentCheck(impl->gpu->Initialize(),"create rain programs",*impl->gpu);
}
void RainRenderNative::DestroyDropModel() { xr_delete(impl->drop); }
const Fsphere& RainRenderNative::DropBounds() const { R_ASSERT(impl->drop); return impl->drop->sphere; }
EnvironmentEffectVertex* RainRenderNative::BeginRain(u32 count)
{ impl->rain_vertices.resize(count); return count?&impl->rain_vertices.front():0; }
void RainRenderNative::EndRain(u32 count)
{
    R_ASSERT(count<=impl->rain_vertices.size());
    if(count)
    {
        QuadIndices(impl->rain_indices,count);
        DrawEffect(*impl->gpu,impl->rain,&impl->rain_vertices.front(),count,&impl->rain_indices.front(),count/2*3,true,
            NativeWetSurfacesEnabled() ? NativeEffect::LitRainStreak : NativeEffect::PlainRainStreak);
    }
}
void RainRenderNative::BeginDrops(u32 capacity)
{
    R_ASSERT(impl->drop);
    impl->vertex_capacity=capacity*u32(impl->drop->vertices.size());
    impl->index_capacity=capacity*u32(impl->drop->indices.size());
    impl->LockDrops();
}
void RainRenderNative::TransferDrop(Fmatrix& transform,u32 color,u32 index)
{
    const u32 vertices=u32(impl->drop->vertices.size()),indices=u32(impl->drop->indices.size());
    R_ASSERT(impl->vertex_cursor+vertices<=impl->drop_vertices.size());
    R_ASSERT(impl->index_cursor+indices<=impl->drop_indices.size());
    impl->drop->Transfer(transform,&impl->drop_vertices[impl->vertex_cursor],color,
        &impl->drop_indices[impl->index_cursor],index*vertices);
    for(u32 i=0;i<vertices;++i)impl->drop_vertices[impl->vertex_cursor+i].contact=transform.c;
    impl->vertex_cursor+=vertices; impl->index_cursor+=indices;
}
void RainRenderNative::FlushDrops()
{
    DrawEffect(*impl->gpu,impl->drop->material,&impl->drop_vertices.front(),impl->vertex_capacity,
        &impl->drop_indices.front(),impl->index_capacity,false,NativeEffect::RainSplash);
    impl->LockDrops();
}
void RainRenderNative::EndDrops(u32 count)
{
    const u32 vertices=count*u32(impl->drop->vertices.size()),indices=count*u32(impl->drop->indices.size());
    R_ASSERT(vertices<=impl->drop_vertices.size() && indices<=impl->drop_indices.size());
    if(count) DrawEffect(*impl->gpu,impl->drop->material,&impl->drop_vertices.front(),vertices,
        &impl->drop_indices.front(),indices,false,NativeEffect::RainSplash);
}

bool RainRenderNative::DetailedImpacts() const
{
    return NativeWetSurfacesEnabled() != FALSE;
}

void RainRenderNative::SubmitImpacts(const RainImpactInstance* impacts,u32 count,u32)
{
    if (!count) return;
    static_assert(sizeof(RainImpactInstance)==32 && offsetof(RainImpactInstance,age)==12 &&
        offsetof(RainImpactInstance,normal)==16 && offsetof(RainImpactInstance,seed)==28,
        "impact instance layout");
    NativeResourcesDX11().InvalidateBindings();
    const HRESULT hr=impl->gpu->DrawRainImpacts(RainEffectFrame(),impacts,count);
    NativeResourcesDX11().InvalidateBindings();
    NativeEnvironmentCheck(hr,"draw close rain impacts",*impl->gpu);
    if (hr==S_OK) NativeEnvironmentCount(count*NativeEnvironmentGPU::ImpactVertexCount,
        count*NativeEnvironmentGPU::ImpactIndexCount);
}

struct LensFlareRenderNative::Impl
{
    std::unique_ptr<NativeEnvironmentGPU> gpu;
    xr_vector<EnvironmentEffectVertex> vertices;
    xr_vector<u16> indices;
};
LensFlareRenderNative::LensFlareRenderNative() : impl(xr_new<Impl>()) {}
LensFlareRenderNative::~LensFlareRenderNative() { xr_delete(impl); }
void LensFlareRenderNative::Release() { LensFlareRenderNative* self=this; xr_delete(self); }
void LensFlareRenderNative::CreateGeometry()
{
    impl->gpu.reset(new NativeEnvironmentGPU(NativeDevice()));
    NativeEnvironmentCheck(impl->gpu->Initialize(),"create flare programs",*impl->gpu);
    QuadIndices(impl->indices,4);
}
void LensFlareRenderNative::DestroyGeometry() { impl->gpu.reset(); }
EnvironmentEffectVertex* LensFlareRenderNative::Begin(u32 maximum)
{ impl->vertices.resize(maximum*4); return maximum?&impl->vertices.front():0; }
void LensFlareRenderNative::End(const EffectShaderRef* shaders,u32 count)
{
    R_ASSERT(count*4<=impl->vertices.size());
    const CEnvironment* env = g_pGamePersistent ? &g_pGamePersistent->Environment() : nullptr;
    for(u32 i=0;i<count;++i) if(shaders[i])
    {
        EnvironmentEffectVertex* quad = &impl->vertices[i*4];
        if (env && env->eff_LensFlare && IsTintedSunSource(*env->eff_LensFlare,shaders[i].get()))
        {
            // The sun source is one uniformly coloured quad. Its opacity already
            // carries the weather transition set by CLensFlare::Render.
            const auto& sky = static_cast<const EnvironmentRenderNative&>(env->environment_render.Get());
            const u32 color = sky.SunDiscColor(quad[0].color);
            for (unsigned v=0; v<4; ++v) quad[v].color = color;
        }
        DrawEffect(*impl->gpu,static_cast<EffectShaderNative*>(shaders[i].get())->material,
            quad,4,&impl->indices.front(),6,false);
    }
}

ThunderboltModelNative::ThunderboltModelNative(IReader* reader) : model(xr_new<NativeDetailModelDX11>(reader)) {}
ThunderboltModelNative::~ThunderboltModelNative() { xr_delete(model); }
void ThunderboltModelNative::Release() { ThunderboltModelNative* self=this; xr_delete(self); }
struct ThunderboltRenderNative::Impl
{
    std::unique_ptr<NativeEnvironmentGPU> gpu;
    xr_vector<EnvironmentEffectVertex> vertices;
    xr_vector<u16> indices;
    EnvironmentEffectVertex gradients[8];
    xr_vector<u16> quad;
};
ThunderboltRenderNative::ThunderboltRenderNative() : impl(xr_new<Impl>()) {}
ThunderboltRenderNative::~ThunderboltRenderNative() { xr_delete(impl); }
void ThunderboltRenderNative::Release() { ThunderboltRenderNative* self=this; xr_delete(self); }
void ThunderboltRenderNative::CreateGeometry()
{
    impl->gpu.reset(new NativeEnvironmentGPU(NativeDevice()));
    NativeEnvironmentCheck(impl->gpu->Initialize(),"create thunderbolt programs",*impl->gpu);
    QuadIndices(impl->quad,4);
}
void ThunderboltRenderNative::DestroyGeometry() { impl->gpu.reset(); }
void ThunderboltRenderNative::RenderModel(IThunderboltModel& resource,Fmatrix& transform,float dv)
{
    const NativeDetailModelDX11* model=static_cast<ThunderboltModelNative&>(resource).model;
    impl->vertices.resize(model->vertices.size()); impl->indices.resize(model->indices.size());
    model->Transfer(transform,&impl->vertices.front(),0xffffffff,&impl->indices.front(),0,0.f,dv,true);
    DrawEffect(*impl->gpu,model->material,&impl->vertices.front(),u32(impl->vertices.size()),
        &impl->indices.front(),u32(impl->indices.size()),true);
}
EnvironmentEffectVertex* ThunderboltRenderNative::BeginGradients() { return impl->gradients; }
void ThunderboltRenderNative::EndGradients(const EffectShaderRef& top,const EffectShaderRef& center)
{
    R_ASSERT(top && center);
    DrawEffect(*impl->gpu,static_cast<EffectShaderNative*>(top.get())->material,impl->gradients,4,&impl->quad.front(),6,false);
    DrawEffect(*impl->gpu,static_cast<EffectShaderNative*>(center.get())->material,impl->gradients+4,4,&impl->quad.front(),6,false);
}
