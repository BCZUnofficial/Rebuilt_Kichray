// Pure native owner: compile without engine PCH, with /EHsc.
#include "NativeCPUAllocation.h"
#include "NativeWorldWallmarkDrawDX11.h"
#include "NativeWorldVertexStreamDX11.h"
#include <limits>

NativeWorldVertexLayoutDX11 NativeWorldWallmarkLayoutDX11()
{
    static const NativeWorldVertexElementDX11 elements[]={
        {0,NativeWorldVertexTypeDX11::Float3,NativeWorldSemanticDX11::Position,0},
        {12,NativeWorldVertexTypeDX11::ColorBGRA8,NativeWorldSemanticDX11::Color,0},
        {16,NativeWorldVertexTypeDX11::Float2,NativeWorldSemanticDX11::Texcoord,0}};
    return {elements,3,sizeof(NativeWorldWallmarkVertexDX11)};
}
NativeWorldWallmarkDrawDX11::NativeWorldWallmarkDrawDX11(NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& s):geometry_(g),stream_(s){}
NativeWorldWallmarkDrawDX11::~NativeWorldWallmarkDrawDX11(){Destroy();}
const char* NativeWorldWallmarkDrawDX11::LastDiagnostic()const{return diagnostic_?diagnostic_:geometry_.LastDiagnostic();}
HRESULT NativeWorldWallmarkDrawDX11::Create()
{
    diagnostic_=nullptr;if(vertices_)return Fail(E_UNEXPECTED,"Wallmark view already created");
    return stream_.CreateView(NativeWorldWallmarkLayoutDX11(),vertices_);
}
void NativeWorldWallmarkDrawDX11::Destroy()
{
    // Only an interrupted own CPU batch can be mapped here. Other borrowers'
    // allocations are never unmapped by this view's destruction.
    if(mapped_){stream_.Unlock(0,sizeof(NativeWorldWallmarkVertexDX11));mapped_=false;}
    stream_.ReleaseView(vertices_);
}
HRESULT NativeWorldWallmarkDrawDX11::Lock(std::uint32_t count,std::uint32_t& offset,void*& vertices)
{
    diagnostic_=nullptr;vertices=nullptr;
    if(!vertices_||mapped_)return Fail(E_UNEXPECTED,"Wallmark Lock requires an unmapped live view");
    HRESULT hr=stream_.Lock(count,sizeof(NativeWorldWallmarkVertexDX11),offset,vertices);
    if(SUCCEEDED(hr))mapped_=true;return hr;
}
HRESULT NativeWorldWallmarkDrawDX11::Unlock(std::uint32_t written)
{
    if(!mapped_)return Fail(E_UNEXPECTED,"Wallmark Unlock without Lock");
    HRESULT hr=stream_.Unlock(written,sizeof(NativeWorldWallmarkVertexDX11));
    if(SUCCEEDED(hr))mapped_=false;return hr;
}
HRESULT NativeWorldWallmarkDrawDX11::Draw(const NativeWorldDrawDX11& prepared,std::uint32_t offset,std::uint32_t triangles,bool suppress_cull)
{
    diagnostic_=nullptr;
    if(!vertices_||mapped_||!triangles||triangles>(std::numeric_limits<std::uint32_t>::max)()/3)
        return Fail(E_INVALIDARG,"Invalid wallmark view/batch range");
    NativeWorldDrawDX11 draw=prepared;draw.vertices=vertices_;draw.indices=nullptr;
    HRESULT hr=suppress_cull?geometry_.RestoreSourceCull(1):S_OK;
    if(SUCCEEDED(hr))hr=geometry_.DrawVertices(draw,triangles*3,offset);
    if(suppress_cull){const HRESULT restore=geometry_.RestoreSourceCull(3);if(SUCCEEDED(hr))hr=restore;}
    return hr;
}
