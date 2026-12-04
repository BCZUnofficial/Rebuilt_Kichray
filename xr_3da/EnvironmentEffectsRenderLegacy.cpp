#include "stdafx.h"
#include "EnvironmentEffectsRenderLegacy.h"

static_assert(sizeof(EnvironmentEffectVertex)==sizeof(FVF::LIT), "SoC effect vertex layout");
static_assert(offsetof(EnvironmentEffectVertex,p)==offsetof(FVF::LIT,p), "effect position");
static_assert(offsetof(EnvironmentEffectVertex,color)==offsetof(FVF::LIT,color), "effect color");
static_assert(offsetof(EnvironmentEffectVertex,t)==offsetof(FVF::LIT,t), "effect texture coordinates");

EffectShaderLegacy::EffectShaderLegacy(LPCSTR name, LPCSTR texture) : references(1)
{ shader.create(name,texture); }
void EffectShaderLegacy::AddRef()
{
    ++references;
    ref_shader retained(shader._get());
    retained._clear();
}
void EffectShaderLegacy::Release()
{
    if (--references)
    {
        ref_shader released(shader._get(),false);
    }
    else
    {
        EffectShaderLegacy* self=this;
        xr_delete(self);
    }
}
bool EffectShaderLegacy::IsValid() const { return !!shader; }

RainRenderLegacy::RainRenderLegacy() : DM_Drop(0) {}
void RainRenderLegacy::Release() { RainRenderLegacy* self=this; xr_delete(self); }
void RainRenderLegacy::Initialize(IReader* model)
{
    DM_Drop=::Render->model_CreateDM(model);
    SH_Rain.create("effects\\rain","fx\\fx_rain");
    hGeom_Rain.create(FVF::F_LIT,RCache.Vertex.Buffer(),RCache.QuadIB);
    hGeom_Drops.create(D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX1,RCache.Vertex.Buffer(),RCache.Index.Buffer());
}
void RainRenderLegacy::DestroyDropModel() { ::Render->model_Delete(DM_Drop); }
const Fsphere& RainRenderLegacy::DropBounds() const { return DM_Drop->bv_sphere; }
EnvironmentEffectVertex* RainRenderLegacy::BeginRain(u32 vertexCount)
{ return (EnvironmentEffectVertex*)RCache.Vertex.Lock(vertexCount,hGeom_Rain->vb_stride,rainOffset); }
void RainRenderLegacy::EndRain(u32 vertexCount)
{
    RCache.Vertex.Unlock(vertexCount,hGeom_Rain->vb_stride);
    if (vertexCount)
    {
        HW.pDevice->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        RCache.set_xform_world(Fidentity);
        RCache.set_Shader(SH_Rain);
        RCache.set_Geometry(hGeom_Rain);
        RCache.Render(D3DPT_TRIANGLELIST,rainOffset,0,vertexCount,0,vertexCount/2);
        HW.pDevice->SetRenderState(D3DRS_CULLMODE,D3DCULL_CCW);
    }
}
void RainRenderLegacy::LockDrops()
{
    vertices=(IRender_DetailModel::fvfVertexOut*)RCache.Vertex.Lock(vertexCapacity,hGeom_Drops->vb_stride,vertexOffset);
    indices=RCache.Index.Lock(indexCapacity,indexOffset);
}
void RainRenderLegacy::BeginDrops(u32 capacity)
{
    RCache.set_Shader(DM_Drop->shader);
    vertexCapacity=capacity*DM_Drop->number_vertices;
    indexCapacity=capacity*DM_Drop->number_indices;
    LockDrops();
}
void RainRenderLegacy::TransferDrop(Fmatrix& transform, u32 color, u32 index)
{
    DM_Drop->transfer(transform,vertices,color,indices,index*DM_Drop->number_vertices);
    vertices+=DM_Drop->number_vertices;
    indices+=DM_Drop->number_indices;
}
void RainRenderLegacy::FlushDrops()
{
    u32 primitives=indexCapacity/3;
    RCache.Vertex.Unlock(vertexCapacity,hGeom_Drops->vb_stride);
    RCache.Index.Unlock(indexCapacity);
    RCache.set_Geometry(hGeom_Drops);
    RCache.Render(D3DPT_TRIANGLELIST,vertexOffset,0,vertexCapacity,indexOffset,primitives);
    LockDrops();
}
void RainRenderLegacy::EndDrops(u32 count)
{
    u32 vertexCount=count*DM_Drop->number_vertices;
    u32 indexCount=count*DM_Drop->number_indices;
    u32 primitives=indexCount/3;
    RCache.Vertex.Unlock(vertexCount,hGeom_Drops->vb_stride);
    RCache.Index.Unlock(indexCount);
    if (count)
    {
        RCache.set_Geometry(hGeom_Drops);
        RCache.Render(D3DPT_TRIANGLELIST,vertexOffset,0,vertexCount,indexOffset,primitives);
    }
}

void LensFlareRenderLegacy::Release() { LensFlareRenderLegacy* self=this; xr_delete(self); }
void LensFlareRenderLegacy::CreateGeometry()
{ hGeom.create(FVF::F_LIT,RCache.Vertex.Buffer(),RCache.QuadIB); }
void LensFlareRenderLegacy::DestroyGeometry() { hGeom.destroy(); }
EnvironmentEffectVertex* LensFlareRenderLegacy::Begin(u32 maximumFlares)
{ return (EnvironmentEffectVertex*)RCache.Vertex.Lock(maximumFlares*4,hGeom.stride(),offset); }
void LensFlareRenderLegacy::End(const EffectShaderRef* shaders, u32 count)
{
    RCache.Vertex.Unlock(count*4,hGeom.stride());
    RCache.set_xform_world(Fidentity);
    RCache.set_Geometry(hGeom);
    for (u32 i=0; i<count; ++i)
    {
        if (shaders[i])
        {
            u32 base=i*4+offset;
            RCache.set_Shader(static_cast<EffectShaderLegacy*>(shaders[i].get())->shader);
            RCache.Render(D3DPT_TRIANGLELIST,base,0,4,0,2);
        }
    }
}

ThunderboltModelLegacy::ThunderboltModelLegacy(IReader* reader) : model(::Render->model_CreateDM(reader)) {}
ThunderboltModelLegacy::~ThunderboltModelLegacy() { ::Render->model_Delete(model); }
void ThunderboltModelLegacy::Release() { ThunderboltModelLegacy* self=this; xr_delete(self); }
void ThunderboltRenderLegacy::Release() { ThunderboltRenderLegacy* self=this; xr_delete(self); }
void ThunderboltRenderLegacy::CreateGeometry()
{
    hGeom_model.create(D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX1,RCache.Vertex.Buffer(),RCache.Index.Buffer());
    hGeom_gradient.create(FVF::F_LIT,RCache.Vertex.Buffer(),RCache.QuadIB);
}
void ThunderboltRenderLegacy::DestroyGeometry()
{
    hGeom_model.destroy();
    hGeom_gradient.destroy();
}
void ThunderboltRenderLegacy::RenderModel(IThunderboltModel& resource, Fmatrix& transform, float dv)
{
    IRender_DetailModel* model=static_cast<ThunderboltModelLegacy&>(resource).model;
    RCache.set_CullMode(CULL_NONE);
    u32 vertexOffset,indexOffset;
    u32 vertexCount=model->number_vertices;
    u32 indexCount=model->number_indices;
    IRender_DetailModel::fvfVertexOut* vertices=(IRender_DetailModel::fvfVertexOut*)RCache.Vertex.Lock(vertexCount,hGeom_model->vb_stride,vertexOffset);
    u16* indices=RCache.Index.Lock(indexCount,indexOffset);
    model->transfer(transform,vertices,0xffffffff,indices,0,0.f,dv);
    RCache.Vertex.Unlock(vertexCount,hGeom_model->vb_stride);
    RCache.Index.Unlock(indexCount);
    RCache.set_xform_world(Fidentity);
    RCache.set_Shader(model->shader);
    RCache.set_Geometry(hGeom_model);
    RCache.Render(D3DPT_TRIANGLELIST,vertexOffset,0,vertexCount,indexOffset,indexCount/3);
    RCache.set_CullMode(CULL_CCW);
}
EnvironmentEffectVertex* ThunderboltRenderLegacy::BeginGradients()
{ return (EnvironmentEffectVertex*)RCache.Vertex.Lock(8,hGeom_gradient.stride(),offset); }
void ThunderboltRenderLegacy::EndGradients(const EffectShaderRef& top, const EffectShaderRef& center)
{
    RCache.Vertex.Unlock(8,hGeom_gradient.stride());
    RCache.set_xform_world(Fidentity);
    RCache.set_Geometry(hGeom_gradient);
    RCache.set_Shader(static_cast<EffectShaderLegacy*>(top.get())->shader);
    RCache.Render(D3DPT_TRIANGLELIST,offset,0,4,0,2);
    RCache.set_Shader(static_cast<EffectShaderLegacy*>(center.get())->shader);
    RCache.Render(D3DPT_TRIANGLELIST,offset+4,0,4,0,2);
}
