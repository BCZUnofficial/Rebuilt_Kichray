#pragma once
#include "NativeWorldGeometryDX11.h"
class NativeWorldVertexStreamDX11;
struct NativeWorldParticleVertexDX11 {float position[3];std::uint32_t color;float uv[2];};
static_assert(sizeof(NativeWorldParticleVertexDX11)==24,"Source particle FVF::LIT stride");
NativeWorldVertexLayoutDX11 NativeWorldParticleLayoutDX11();
// Borrowed world ring, independent native QuadIB. Caller selects the source
// phase/material/matrices and prepares the packet before Draw. No frame Flush.
class NativeWorldParticleDrawDX11
{
public:
    NativeWorldParticleDrawDX11(NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldParticleDrawDX11();
    HRESULT Create();void Destroy();void ResetBegin();HRESULT ResetEnd();
    HRESULT Lock(std::uint32_t maximum_vertices,std::uint32_t& offset,void*& vertices);
    HRESULT Unlock(std::uint32_t written_vertices);
    HRESULT Draw(const NativeWorldDrawDX11& prepared,std::uint32_t offset,
                 std::uint32_t used_vertices,std::uint32_t source_cull);
    NativeWorldVertexBufferDX11* BorrowedVertices()const{return vertices_;}
    const char* LastDiagnostic()const;
private:
    NativeWorldParticleDrawDX11(const NativeWorldParticleDrawDX11&)=delete;
    NativeWorldParticleDrawDX11& operator=(const NativeWorldParticleDrawDX11&)=delete;
    NativeWorldGeometryDX11& geometry_;NativeWorldVertexStreamDX11& stream_;
    NativeWorldVertexBufferDX11* vertices_=nullptr;NativeWorldIndexBufferDX11* indices_=nullptr;
    bool mapped_=false;const char* diagnostic_=nullptr;
    HRESULT Fail(HRESULT hr,const char* text){diagnostic_=text;return hr;}
};
