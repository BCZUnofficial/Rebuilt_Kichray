#include "stdafx.h"
#include "UIRenderLegacy.h"
#include <cstddef>

static_assert(sizeof(UIVertex)==28 && sizeof(UIVertex)==sizeof(FVF::TL), "UI vertex size");
static_assert(alignof(UIVertex)==alignof(FVF::TL), "UI vertex alignment");
static_assert(offsetof(UIVertex,p)==offsetof(FVF::TL,p), "UI position offset");
static_assert(offsetof(UIVertex,color)==offsetof(FVF::TL,color), "UI color offset");
static_assert(offsetof(UIVertex,uv)==offsetof(FVF::TL,uv), "UI texture offset");
static_assert(sizeof(UIColorVertex)==20 && sizeof(UIColorVertex)==sizeof(FVF::TL0uv), "UI color vertex size");
static_assert(alignof(UIColorVertex)==alignof(FVF::TL0uv), "UI color vertex alignment");
static_assert(offsetof(UIColorVertex,p)==offsetof(FVF::TL0uv,p), "UI color position offset");
static_assert(offsetof(UIColorVertex,color)==offsetof(FVF::TL0uv,color), "UI diffuse offset");

UIShaderResource* UIRenderLegacy::CreateShader(LPCSTR shader, LPCSTR textures, LPCSTR constants, LPCSTR matrices)
{
    ref_shader value; value.create(shader,textures,constants,matrices);
    UIShaderResource* result=reinterpret_cast<UIShaderResource*>(value._get());
    value._clear(); return result;
}
void UIRenderLegacy::RetainShader(UIShaderResource* p)
{ ref_shader value(reinterpret_cast<Shader*>(p)); value._clear(); }
void UIRenderLegacy::ReleaseShader(UIShaderResource* p)
{ ref_shader value(reinterpret_cast<Shader*>(p),false); }
UIGeometryResource* UIRenderLegacy::CreateGeometry(UIGeometryKind kind)
{
    ref_geom value;
    switch (kind)
    {
    case UITextureVertices: value.create(FVF::F_TL,RCache.Vertex.Buffer(),0); break;
    case UIColorVertices: value.create(FVF::F_TL0uv,RCache.Vertex.Buffer(),0); break;
    case UITextureQuadVertices: value.create(FVF::F_TL,RCache.Vertex.Buffer(),RCache.QuadIB); break;
    }
    UIGeometryResource* result=reinterpret_cast<UIGeometryResource*>(value._get());
    value._clear(); return result;
}
void UIRenderLegacy::RetainGeometry(UIGeometryResource* p)
{ ref_geom value(reinterpret_cast<SGeometry*>(p)); value._clear(); }
void UIRenderLegacy::ReleaseGeometry(UIGeometryResource* p)
{ ref_geom value(reinterpret_cast<SGeometry*>(p),false); }
u32 UIRenderLegacy::GeometryStride(UIGeometryResource* p) const
{ return reinterpret_cast<SGeometry*>(p)->vb_stride; }
void UIRenderLegacy::RetainTexture(UITextureResource* p)
{ ref_texture value(reinterpret_cast<CTexture*>(p)); value._clear(); }
void UIRenderLegacy::ReleaseTexture(UITextureResource* p)
{ ref_texture value(reinterpret_cast<CTexture*>(p),false); }
u32 UIRenderLegacy::TextureWidth(UITextureResource* p) { return reinterpret_cast<CTexture*>(p)->get_Width(); }
u32 UIRenderLegacy::TextureHeight(UITextureResource* p) { return reinterpret_cast<CTexture*>(p)->get_Height(); }
void UIRenderLegacy::VideoSync(UITextureResource* p, u32 time) { reinterpret_cast<CTexture*>(p)->video_Sync(time); }
void UIRenderLegacy::VideoPlay(UITextureResource* p, BOOL looped, u32 time) { reinterpret_cast<CTexture*>(p)->video_Play(looped,time); }
void UIRenderLegacy::VideoPause(UITextureResource* p, BOOL state) { reinterpret_cast<CTexture*>(p)->video_Pause(state); }
void UIRenderLegacy::VideoStop(UITextureResource* p) { reinterpret_cast<CTexture*>(p)->video_Stop(); }
BOOL UIRenderLegacy::VideoIsPlaying(UITextureResource* p) { return reinterpret_cast<CTexture*>(p)->video_IsPlaying(); }
UITextureResource* UIRenderLegacy::ActiveTexture(u32 stage)
{ return reinterpret_cast<UITextureResource*>(RCache.get_ActiveTexture(stage)); }
void UIRenderLegacy::BindShader(UIShaderResource* p) { RCache.set_Shader(reinterpret_cast<Shader*>(p)); }
void UIRenderLegacy::BindGeometry(UIGeometryResource* p) { RCache.set_Geometry(reinterpret_cast<SGeometry*>(p)); }
void UIRenderLegacy::SetAlphaRef(u32 value) { CHK_DX(HW.pDevice->SetRenderState(D3DRS_ALPHAREF,value)); }
void UIRenderLegacy::SetScissor(Irect* rect) { RCache.set_Scissor(rect); }
UIVertex* UIRenderLegacy::LockVertices(u32 count, u32 stride, u32& offset)
{ return reinterpret_cast<UIVertex*>(RCache.Vertex.Lock(count,stride,offset)); }
UIColorVertex* UIRenderLegacy::LockColorVertices(u32 count, u32 stride, u32& offset)
{ return reinterpret_cast<UIColorVertex*>(RCache.Vertex.Lock(count,stride,offset)); }
void UIRenderLegacy::UnlockVertices(u32 count, u32 stride) { RCache.Vertex.Unlock(count,stride); }
void UIRenderLegacy::Draw(Primitive type, u32 offset, u32 primitive_count)
{
    switch (type)
    {
    case TriangleList: RCache.Render(D3DPT_TRIANGLELIST,offset,primitive_count); break;
    case TriangleFan: RCache.Render(D3DPT_TRIANGLEFAN,offset,primitive_count); break;
    case LineStrip: RCache.Render(D3DPT_LINESTRIP,offset,primitive_count); break;
    case LineList: RCache.Render(D3DPT_LINELIST,offset,primitive_count); break;
    }
}
void UIRenderLegacy::DrawIndexed(Primitive type, u32 offset, u32 start_vertex, u32 vertex_count, u32 start_index, u32 primitive_count)
{
    switch (type)
    {
    case TriangleList: RCache.Render(D3DPT_TRIANGLELIST,offset,start_vertex,vertex_count,start_index,primitive_count); break;
    case TriangleFan: RCache.Render(D3DPT_TRIANGLEFAN,offset,start_vertex,vertex_count,start_index,primitive_count); break;
    case LineStrip: RCache.Render(D3DPT_LINESTRIP,offset,start_vertex,vertex_count,start_index,primitive_count); break;
    case LineList: RCache.Render(D3DPT_LINELIST,offset,start_vertex,vertex_count,start_index,primitive_count); break;
    }
}
bool UIRenderLegacy::SupportsMovieShader() const
{
    u32 v_dev=CAP_VERSION(HW.Caps.raster_major,HW.Caps.raster_minor);
    u32 v_need=CAP_VERSION(2,0);
    return v_dev>=v_need;
}
