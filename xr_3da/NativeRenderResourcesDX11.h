#pragma once

#include "IUIRender.h"
#include <cstdint>

class NativeDeviceDX11;
struct ID3D11ShaderResourceView;
struct NativeTextureDX11;
struct NativeMaterialDX11;
struct NativeUIGeometryDX11;
enum NativeCullModeDX11 { NativeCullNone, NativeCullClockwise, NativeCullCounterClockwise };

struct NativeTextureDescDX11
{
    std::uint32_t width, height, mip_count;
    std::uint32_t video_width, video_height;
    bool cube, video;
};

struct NativeMaterialDescDX11
{
    std::uint32_t blend_mode, alpha_ref;
    bool screen_set, z_test, z_write, lighting, fog, clamp;
};

// Private native-renderer service. No legacy GPU object enters this interface.
// The device is borrowed; cache, resources, programs and streams are owned here.
class NativeRenderResourcesDX11
{
    struct Impl;
    Impl* implementation;
    NativeRenderResourcesDX11(const NativeRenderResourcesDX11&);
    NativeRenderResourcesDX11& operator=(const NativeRenderResourcesDX11&);
public:
    explicit NativeRenderResourcesDX11(NativeDeviceDX11& device);
    ~NativeRenderResourcesDX11();

    NativeTextureDX11* AcquireTexture(LPCSTR name);
    void RequireDetailMipmaps(NativeTextureDX11& texture);
    // Same explicit loading boundary as the source resource manager. A later
    // Prepare/Describe still loads a texture if it is needed during loading.
    // Owner-only CPU DDS batches. VFS/normalization/GPU publication remain on
    // this thread; an early bind completes its request. Independent of deferred.
    void BeginTextureBatch();
    void FinishTextureBatch();
    void CancelTextureBatch(bool device_reset=false);
    void SetDeferredTextureLoading(bool enabled);
    void UploadDeferredTextures();
    void RetainTexture(NativeTextureDX11* texture);
    void ReleaseTexture(NativeTextureDX11*& texture);
    NativeTextureDescDX11 DescribeTexture(NativeTextureDX11& texture);
    // View is borrowed. Prepare performs source-timed sequence/video updates.
    ID3D11ShaderResourceView* TextureView(NativeTextureDX11& texture);
    void SetTextureView(NativeTextureDX11& texture, ID3D11ShaderResourceView* view);
    void PrepareTexture(NativeTextureDX11& texture, std::uint32_t continual_time);
    // Period of a prepared animated texture, including the return leg for ping-pong sequences.
    std::uint64_t TextureSequencePeriodMs(const NativeTextureDX11& texture) const;
    void VideoSync(NativeTextureDX11& texture, std::uint32_t time);
    void VideoPlay(NativeTextureDX11& texture, BOOL looped, std::uint32_t time = 0xFFFFFFFF);
    void VideoPause(NativeTextureDX11& texture, BOOL state);
    void VideoStop(NativeTextureDX11& texture);
    BOOL VideoIsPlaying(NativeTextureDX11& texture);

    NativeMaterialDX11* AcquireMaterial(LPCSTR shader, LPCSTR textures = 0,
                                       LPCSTR constants = 0, LPCSTR matrices = 0);
    void RetainMaterial(NativeMaterialDX11* material);
    void ReleaseMaterial(NativeMaterialDX11*& material);
    NativeMaterialDescDX11 DescribeMaterial(const NativeMaterialDX11& material) const;
    NativeTextureDX11* MaterialTexture(NativeMaterialDX11& material, std::uint32_t stage) const;
    // Canonical state/texture identities preserve source bind side effects.
    void BindMaterial(NativeMaterialDX11& material);
    NativeTextureDX11* ActiveTexture(std::uint32_t stage) const;

    NativeUIGeometryDX11* AcquireGeometry(UIGeometryKind kind);
    void RetainGeometry(NativeUIGeometryDX11* geometry);
    void ReleaseGeometry(NativeUIGeometryDX11*& geometry);
    std::uint32_t GeometryStride(const NativeUIGeometryDX11& geometry) const;
    void BindGeometry(const NativeUIGeometryDX11& geometry);
    void* LockVertices(std::uint32_t count, std::uint32_t stride, std::uint32_t& offset);
    void UnlockVertices(std::uint32_t count, std::uint32_t stride);
    void Draw(IUIRender::Primitive primitive, std::uint32_t offset, std::uint32_t primitive_count);
    void DrawTriangleStrip(std::uint32_t offset, std::uint32_t primitive_count);
    void DrawIndexed(IUIRender::Primitive primitive, std::uint32_t offset,
                     std::uint32_t start_vertex, std::uint32_t vertex_count,
                     std::uint32_t start_index, std::uint32_t primitive_count);

    // Renderer-owned frame/resize boundary; reset invalidates native binding cache.
    void BeginFrame(std::uint32_t width, std::uint32_t height);
    void ClearTarget(std::uint32_t argb);
    void ClearRectangle(const Irect& rect, std::uint32_t argb);
    // Required after external pipeline changes, including every OM target
    // bind. The next draw lazily inspects that target's alpha-test precision.
    void InvalidateBindings();
    void SetAlphaRef(std::uint32_t value);
    void SetScissor(const Irect* rect);
    void SetCullMode(NativeCullModeDX11 mode);
    void SetSamplerGlobals(std::uint32_t max_anisotropy, float mip_bias);
    void GetSamplerGlobals(std::uint32_t& max_anisotropy, float& mip_bias) const;
    void ApplyAnisotropy(std::uint32_t max_anisotropy);
    void ApplyMipBias(float mip_bias);
    std::uint32_t TextureMemoryBytes() const;
    std::uint32_t TextureCount() const;
    void GetSourceMemoryUsage(std::uint32_t& base_bytes,std::uint32_t& base_count,
        std::uint32_t& lightmap_bytes,std::uint32_t& lightmap_count) const;
    void DumpResources(bool brief) const;
    void ResetDeviceResources();
};

// Defined by the backend selector; its lifetime exceeds all native service owners.
NativeRenderResourcesDX11& NativeResourcesDX11();
