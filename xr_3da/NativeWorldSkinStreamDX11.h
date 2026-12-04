#pragma once
#include "NativeModelDrawSource.h"
#include "NativeWorldVertexStreamDX11.h"

// Engine bridge only. No legacy buffer, shader, device, or resource owner.
class NativeWorldSkinStreamDX11 final : public INativeModelSkinStream
{
public:
    explicit NativeWorldSkinStreamDX11(NativeWorldVertexStreamDX11& stream) : stream_(stream) {}
    ~NativeWorldSkinStreamDX11() { Destroy(); }
    HRESULT Create(); // Attach the source 32-byte view to the shared stream.
    void Destroy() { stream_.ReleaseView(buffer_); }
    void ResetBegin() { Destroy(); }
    HRESULT ResetEnd() { return Create(); }
    u32 DiscardId() const override { return stream_.DiscardId(); }
    vertRender* Lock(u32 vertex_count,u32 stride,u32& vertex_offset) override;
    void Unlock(u32 vertex_count,u32 stride) override;
    NativeWorldVertexBufferDX11* BorrowedBuffer() const { return buffer_; }
private:
    NativeWorldVertexStreamDX11& stream_;
    NativeWorldVertexBufferDX11* buffer_=nullptr;
};
