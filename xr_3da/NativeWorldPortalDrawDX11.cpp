#include "NativeCPUAllocation.h"
#include "NativeWorldPortalDrawDX11.h"
#include <cstring>
namespace {
NativeWorldVertexLayoutDX11 PortalLayout()
{
    static const NativeWorldVertexElementDX11 elements[]={
        {0,NativeWorldVertexTypeDX11::Float3,NativeWorldSemanticDX11::Position,0},
        {12,NativeWorldVertexTypeDX11::ColorBGRA8,NativeWorldSemanticDX11::Color,0}};
    return {elements,2,16};
}
}
NativeWorldPortalDrawDX11::NativeWorldPortalDrawDX11(NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& s):geometry_(g),stream_(s){}
NativeWorldPortalDrawDX11::~NativeWorldPortalDrawDX11(){geometry_.DestroyProgram(program_);ResetBegin();}
const char* NativeWorldPortalDrawDX11::LastDiagnostic()const{return geometry_.LastDiagnostic();}
void NativeWorldPortalDrawDX11::ResetBegin(){stream_.ReleaseView(vertices_);}
HRESULT NativeWorldPortalDrawDX11::ResetEnd(){return stream_.CreateView(PortalLayout(),vertices_);}
HRESULT NativeWorldPortalDrawDX11::Create()
{
    HRESULT hr=ResetEnd();if(FAILED(hr))return hr;
    NativeWorldProgramDescDX11 d={};d.vertex_shader="portal";d.pixel_shader="simple_color";
    d.skin=NativeWorldSkinDX11::Rigid;d.fog=true;
    d.state={true,false,true,false,4,5,6,1,5,0,3,15};
    return geometry_.CreateProgram(d,*vertices_,program_);
}
HRESULT NativeWorldPortalDrawDX11::Draw(const void* vertices,std::uint32_t count,const NativeWorldConstantsDX11& constants,
    const NativeWorldGeometryDX11::SurfacePass& target,float mip_bias)
{
    if(!vertices||!count||count%3||!vertices_||!program_)return E_INVALIDARG;
    std::uint32_t offset=0;void* mapped=nullptr;
    HRESULT hr=stream_.Lock(count,16,offset,mapped);if(FAILED(hr))return hr;
    std::memcpy(mapped,vertices,std::size_t(count)*16);hr=stream_.Unlock(count,16);if(FAILED(hr))return hr;
    auto pass=target;pass.cull=1;
    hr=geometry_.BeginSurfacePass(pass,1,mip_bias);if(FAILED(hr))return hr;
    NativeWorldDrawDX11 draw={};draw.vertices=vertices_;draw.program=program_;draw.constants=&constants;
    const HRESULT rendered=geometry_.DrawVertices(draw,count,offset);
    const HRESULT ended=geometry_.EndSurfacePass();
    const HRESULT restored=geometry_.RestoreSourceCull(3);
    return FAILED(rendered)?rendered:FAILED(ended)?ended:restored;
}
