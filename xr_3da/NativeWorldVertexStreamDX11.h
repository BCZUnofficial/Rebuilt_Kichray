#pragma once
#include "NativeWorldGeometryDX11.h"
#include <vector>

// Independent native storage with the selected SoC _VertexStream cursor rules.
// The host supplies the source size and declaration; this owner never grows it.
class NativeWorldVertexStreamDX11
{
public:
    explicit NativeWorldVertexStreamDX11(NativeWorldGeometryDX11& geometry) : geometry_(geometry) {}
    ~NativeWorldVertexStreamDX11();
    NativeWorldVertexStreamDX11(const NativeWorldVertexStreamDX11&) = delete;
    NativeWorldVertexStreamDX11& operator=(const NativeWorldVertexStreamDX11&) = delete;
    HRESULT Create(std::uint32_t byte_count,const NativeWorldVertexLayoutDX11&);
    HRESULT Create(std::uint32_t byte_count); // Byte-capacity storage, no draw layout.
    // Views are owned by this stream. Borrowers must detach before reset or
    // destruction; no borrowed view may survive into a new allocation lifetime.
    HRESULT CreateView(const NativeWorldVertexLayoutDX11&,NativeWorldVertexBufferDX11*&);
    void ReleaseView(NativeWorldVertexBufferDX11*&);
    void Destroy();
    void ResetBegin() { Destroy(); }
    HRESULT ResetEnd(std::uint32_t byte_count,const NativeWorldVertexLayoutDX11& layout) { return Create(byte_count,layout); }
    HRESULT Flush();
    HRESULT Lock(std::uint32_t vertex_count,std::uint32_t stride,std::uint32_t& vertex_offset,void*& data);
    HRESULT Unlock(std::uint32_t vertex_count,std::uint32_t stride);
    std::uint32_t DiscardId() const { return discard_id_; }
    NativeWorldVertexBufferDX11* BorrowedBuffer() const { return buffer_; }
private:
    NativeWorldGeometryDX11& geometry_;
    NativeWorldVertexBufferDX11* buffer_=nullptr;
    std::vector<NativeWorldVertexBufferDX11*> views_;
    std::uint32_t size_=0,position_=0,discard_id_=0,locked_count_=0,locked_stride_=0;
};
