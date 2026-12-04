#pragma once
#include "NativeWorldGeometryDX11.h"

class NativeWorldVertexStreamDX11;

// Literal FVF::LIT CPU transport: raw D3DCOLOR bits, no repacking/normalization.
struct NativeWorldWallmarkVertexDX11
{
    float position[3];
    std::uint32_t color;
    float uv[2];
};
static_assert(sizeof(NativeWorldWallmarkVertexDX11)==24,"Source wallmark vertex stride");
NativeWorldVertexLayoutDX11 NativeWorldWallmarkLayoutDX11();

// Borrows one shared world ring. It does not choose material, visibility, TTL,
// matrices, phase targets, batch boundaries or frame Flush cadence.
class NativeWorldWallmarkDrawDX11
{
public:
    NativeWorldWallmarkDrawDX11(NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldWallmarkDrawDX11();
    HRESULT Create();
    void Destroy();
    void ResetBegin(){Destroy();}
    HRESULT ResetEnd(){return Create();}
    HRESULT Lock(std::uint32_t count,std::uint32_t& offset,void*& vertices);
    HRESULT Unlock(std::uint32_t written);
    HRESULT Draw(const NativeWorldDrawDX11& prepared,std::uint32_t offset,std::uint32_t triangles,bool suppress_cull);
    NativeWorldVertexBufferDX11* BorrowedVertices() const{return vertices_;}
    const char* LastDiagnostic()const;
private:
    NativeWorldGeometryDX11& geometry_;
    NativeWorldVertexStreamDX11& stream_;
    NativeWorldVertexBufferDX11* vertices_=nullptr;
    bool mapped_=false;
    const char* diagnostic_=nullptr;
    HRESULT Fail(HRESULT hr,const char* message){diagnostic_=message;return hr;}
    NativeWorldWallmarkDrawDX11(const NativeWorldWallmarkDrawDX11&)=delete;
    NativeWorldWallmarkDrawDX11& operator=(const NativeWorldWallmarkDrawDX11&)=delete;
};
