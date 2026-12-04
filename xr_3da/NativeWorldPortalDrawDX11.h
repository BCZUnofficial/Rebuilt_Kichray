#pragma once
#include "NativeWorldVertexStreamDX11.h"

// Source portal.s/portal.vs/simple_color.ps, FVF::L and one non-indexed list.
// CPU traversal owns fade ordering/vertices; this owner borrows its targets.
class NativeWorldPortalDrawDX11
{
public:
    NativeWorldPortalDrawDX11(NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldPortalDrawDX11();
    HRESULT Create();
    void ResetBegin();HRESULT ResetEnd();
    HRESULT Draw(const void* source_vertices,std::uint32_t count,const NativeWorldConstantsDX11&,
                 const NativeWorldGeometryDX11::SurfacePass&,float mip_bias);
    const char* LastDiagnostic()const;
private:
    NativeWorldGeometryDX11& geometry_;
    NativeWorldVertexStreamDX11& stream_;
    NativeWorldVertexBufferDX11* vertices_=nullptr;
    NativeWorldProgramDX11* program_=nullptr;
};
