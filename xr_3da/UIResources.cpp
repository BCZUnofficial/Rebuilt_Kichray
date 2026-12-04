#include "stdafx.h"
#include "IUIRender.h"
#include "IRenderDeviceBackend.h"

IUIRender& GetUIRender() { return GetRenderDeviceBackend().GetUIRender(); }

UIShader::UIShader(int) : owner(0), resource(0) {}
UIShader::UIShader(const UIShader& rhs) : owner(rhs.owner), resource(rhs.resource)
{ if (resource) owner->RetainShader(resource); }
UIShader::~UIShader() { destroy(); }
UIShader& UIShader::operator=(const UIShader& rhs)
{
    if (rhs.resource) rhs.owner->RetainShader(rhs.resource);
    if (resource) owner->ReleaseShader(resource);
    owner=rhs.owner; resource=rhs.resource; return *this;
}
UIShader& UIShader::operator=(int) { destroy(); return *this; }
void UIShader::create(LPCSTR shader, LPCSTR textures, LPCSTR constants, LPCSTR matrices)
{
    IUIRender& service=GetUIRender();
    UIShaderResource* value=service.CreateShader(shader,textures,constants,matrices);
    destroy(); owner=&service; resource=value;
}
void UIShader::destroy()
{ if (resource) owner->ReleaseShader(resource); owner=0; resource=0; }

UIGeometry::UIGeometry(int) : owner(0), resource(0) {}
UIGeometry::UIGeometry(const UIGeometry& rhs) : owner(rhs.owner), resource(rhs.resource)
{ if (resource) owner->RetainGeometry(resource); }
UIGeometry::~UIGeometry() { destroy(); }
UIGeometry& UIGeometry::operator=(const UIGeometry& rhs)
{
    if (rhs.resource) rhs.owner->RetainGeometry(rhs.resource);
    if (resource) owner->ReleaseGeometry(resource);
    owner=rhs.owner; resource=rhs.resource; return *this;
}
UIGeometry& UIGeometry::operator=(int) { destroy(); return *this; }
void UIGeometry::create(UIGeometryKind kind)
{
    IUIRender& service=GetUIRender();
    UIGeometryResource* value=service.CreateGeometry(kind);
    destroy(); owner=&service; resource=value;
}
void UIGeometry::destroy()
{ if (resource) owner->ReleaseGeometry(resource); owner=0; resource=0; }
u32 UIGeometry::stride() const { return owner->GeometryStride(resource); }

UITextureView::UITextureView(int) : owner(0), resource(0) {}
UITextureView::UITextureView(IUIRender& service, UITextureResource* value) : owner(&service), resource(value) {}
UITextureView& UITextureView::operator=(int) { owner=0; resource=0; return *this; }
u32 UITextureView::get_Width() const { return owner->TextureWidth(resource); }
u32 UITextureView::get_Height() const { return owner->TextureHeight(resource); }
void UITextureView::video_Sync(u32 time) const { owner->VideoSync(resource,time); }
void UITextureView::video_Play(BOOL looped, u32 time) const { owner->VideoPlay(resource,looped,time); }
void UITextureView::video_Pause(BOOL state) const { owner->VideoPause(resource,state); }
void UITextureView::video_Stop() const { owner->VideoStop(resource); }
BOOL UITextureView::video_IsPlaying() const { return owner->VideoIsPlaying(resource); }

UITexture::UITexture(int) : UITextureView() {}
UITexture::UITexture(const UITexture& rhs) : UITextureView() { Assign(rhs); }
UITexture::UITexture(const UITextureView& rhs) : UITextureView() { Assign(rhs); }
UITexture::~UITexture() { destroy(); }
void UITexture::Assign(const UITextureView& rhs)
{
    // Copy first: retain-before-release is also required for self-assignment.
    UITextureView value=rhs;
    if (value.resource) value.owner->RetainTexture(value.resource);
    destroy(); owner=value.owner; resource=value.resource;
}
UITexture& UITexture::operator=(const UITexture& rhs) { Assign(rhs); return *this; }
UITexture& UITexture::operator=(const UITextureView& rhs) { Assign(rhs); return *this; }
UITexture& UITexture::operator=(int) { destroy(); return *this; }
void UITexture::destroy()
{ if (resource) owner->ReleaseTexture(resource); owner=0; resource=0; }
