#include "stdafx.h"
#include "UIRenderNative.h"
#include "NativeRenderResourcesDX11.h"
#include <cstddef>

static_assert(sizeof(UIVertex)==28 && offsetof(UIVertex,color)==16 && offsetof(UIVertex,uv)==20,"native UI vertex layout");
static_assert(sizeof(UIColorVertex)==20 && offsetof(UIColorVertex,color)==16,"native UI color layout");
UIShaderResource* UIRenderNative::CreateShader(LPCSTR s,LPCSTR t,LPCSTR c,LPCSTR m)
{ return reinterpret_cast<UIShaderResource*>(NativeResourcesDX11().AcquireMaterial(s,t,c,m)); }
UIGeometryResource* UIRenderNative::CreateGeometry(UIGeometryKind k)
{ return reinterpret_cast<UIGeometryResource*>(NativeResourcesDX11().AcquireGeometry(k)); }
void UIRenderNative::RetainShader(UIShaderResource* p)
{ NativeResourcesDX11().RetainMaterial(reinterpret_cast<NativeMaterialDX11*>(p)); }
void UIRenderNative::ReleaseShader(UIShaderResource* p)
{ NativeMaterialDX11* value=reinterpret_cast<NativeMaterialDX11*>(p); NativeResourcesDX11().ReleaseMaterial(value); }
void UIRenderNative::RetainGeometry(UIGeometryResource* p)
{ NativeResourcesDX11().RetainGeometry(reinterpret_cast<NativeUIGeometryDX11*>(p)); }
void UIRenderNative::ReleaseGeometry(UIGeometryResource* p)
{ NativeUIGeometryDX11* value=reinterpret_cast<NativeUIGeometryDX11*>(p); NativeResourcesDX11().ReleaseGeometry(value); }
void UIRenderNative::RetainTexture(UITextureResource* p)
{ NativeResourcesDX11().RetainTexture(reinterpret_cast<NativeTextureDX11*>(p)); }
void UIRenderNative::ReleaseTexture(UITextureResource* p)
{ NativeTextureDX11* value=reinterpret_cast<NativeTextureDX11*>(p); NativeResourcesDX11().ReleaseTexture(value); }
u32 UIRenderNative::GeometryStride(UIGeometryResource* p)const
{ return NativeResourcesDX11().GeometryStride(*reinterpret_cast<NativeUIGeometryDX11*>(p)); }
u32 UIRenderNative::TextureWidth(UITextureResource* p)
{ return NativeResourcesDX11().DescribeTexture(*reinterpret_cast<NativeTextureDX11*>(p)).width; }
u32 UIRenderNative::TextureHeight(UITextureResource* p)
{ return NativeResourcesDX11().DescribeTexture(*reinterpret_cast<NativeTextureDX11*>(p)).height; }
void UIRenderNative::VideoSync(UITextureResource* p,u32 time)
{ NativeResourcesDX11().VideoSync(*reinterpret_cast<NativeTextureDX11*>(p),time); }
void UIRenderNative::VideoPlay(UITextureResource* p,BOOL looped,u32 time)
{ NativeResourcesDX11().VideoPlay(*reinterpret_cast<NativeTextureDX11*>(p),looped,time); }
void UIRenderNative::VideoPause(UITextureResource* p,BOOL state)
{ NativeResourcesDX11().VideoPause(*reinterpret_cast<NativeTextureDX11*>(p),state); }
void UIRenderNative::VideoStop(UITextureResource* p)
{ NativeResourcesDX11().VideoStop(*reinterpret_cast<NativeTextureDX11*>(p)); }
BOOL UIRenderNative::VideoIsPlaying(UITextureResource* p)
{ return NativeResourcesDX11().VideoIsPlaying(*reinterpret_cast<NativeTextureDX11*>(p)); }
UITextureResource* UIRenderNative::ActiveTexture(u32 stage)
{ return reinterpret_cast<UITextureResource*>(NativeResourcesDX11().ActiveTexture(stage)); }
void UIRenderNative::BindShader(UIShaderResource* p)
{ R_ASSERT(p);NativeResourcesDX11().BindMaterial(*reinterpret_cast<NativeMaterialDX11*>(p)); }
void UIRenderNative::BindGeometry(UIGeometryResource* p)
{ R_ASSERT(p);NativeResourcesDX11().BindGeometry(*reinterpret_cast<NativeUIGeometryDX11*>(p)); }
void UIRenderNative::SetAlphaRef(u32 value) { NativeResourcesDX11().SetAlphaRef(value); }
void UIRenderNative::SetScissor(Irect* rect) { NativeResourcesDX11().SetScissor(rect); }
UIVertex* UIRenderNative::LockVertices(u32 count,u32 stride,u32& offset)
{ return static_cast<UIVertex*>(NativeResourcesDX11().LockVertices(count,stride,offset)); }
UIColorVertex* UIRenderNative::LockColorVertices(u32 count,u32 stride,u32& offset)
{ return static_cast<UIColorVertex*>(NativeResourcesDX11().LockVertices(count,stride,offset)); }
void UIRenderNative::UnlockVertices(u32 count,u32 stride) { NativeResourcesDX11().UnlockVertices(count,stride); }
void UIRenderNative::Draw(Primitive type,u32 offset,u32 count) { NativeResourcesDX11().Draw(type,offset,count); }
void UIRenderNative::DrawIndexed(Primitive type,u32 offset,u32 start,u32 vertices,u32 index,u32 count)
{ NativeResourcesDX11().DrawIndexed(type,offset,start,vertices,index,count); }
bool UIRenderNative::SupportsMovieShader()const { return true; }
