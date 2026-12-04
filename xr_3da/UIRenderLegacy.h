#pragma once
#include "IUIRender.h"

class UIRenderLegacy : public IUIRender
{
protected:
    virtual UIShaderResource* CreateShader(LPCSTR shader, LPCSTR textures, LPCSTR constants, LPCSTR matrices);
    virtual void RetainShader(UIShaderResource*);
    virtual void ReleaseShader(UIShaderResource*);
    virtual UIGeometryResource* CreateGeometry(UIGeometryKind kind);
    virtual void RetainGeometry(UIGeometryResource*);
    virtual void ReleaseGeometry(UIGeometryResource*);
    virtual u32 GeometryStride(UIGeometryResource*) const;
    virtual void RetainTexture(UITextureResource*);
    virtual void ReleaseTexture(UITextureResource*);
    virtual u32 TextureWidth(UITextureResource*);
    virtual u32 TextureHeight(UITextureResource*);
    virtual void VideoSync(UITextureResource*, u32 time);
    virtual void VideoPlay(UITextureResource*, BOOL looped, u32 time);
    virtual void VideoPause(UITextureResource*, BOOL state);
    virtual void VideoStop(UITextureResource*);
    virtual BOOL VideoIsPlaying(UITextureResource*);
    virtual UITextureResource* ActiveTexture(u32 stage);
    virtual void BindShader(UIShaderResource*);
    virtual void BindGeometry(UIGeometryResource*);
public:
    virtual void SetAlphaRef(u32 value);
    virtual void SetScissor(Irect* rect);
    virtual UIVertex* LockVertices(u32 count, u32 stride, u32& offset);
    virtual UIColorVertex* LockColorVertices(u32 count, u32 stride, u32& offset);
    virtual void UnlockVertices(u32 count, u32 stride);
    virtual void Draw(Primitive type, u32 offset, u32 primitive_count);
    virtual void DrawIndexed(Primitive type, u32 offset, u32 start_vertex, u32 vertex_count, u32 start_index, u32 primitive_count);
    virtual bool SupportsMovieShader() const;
};
