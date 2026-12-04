#include "NativeCPUAllocation.h"
#include "NativeWorldParticleDrawDX11.h"
#include "NativeWorldVertexStreamDX11.h"
#include <vector>
#include <limits>
NativeWorldVertexLayoutDX11 NativeWorldParticleLayoutDX11()
{
    static const NativeWorldVertexElementDX11 elements[]={
        {0,NativeWorldVertexTypeDX11::Float3,NativeWorldSemanticDX11::Position,0},
        {12,NativeWorldVertexTypeDX11::ColorBGRA8,NativeWorldSemanticDX11::Color,0},
        {16,NativeWorldVertexTypeDX11::Float2,NativeWorldSemanticDX11::Texcoord,0}};
    return {elements,3,24};
}
NativeWorldParticleDrawDX11::NativeWorldParticleDrawDX11(NativeWorldGeometryDX11& g,NativeWorldVertexStreamDX11& s):geometry_(g),stream_(s){}
NativeWorldParticleDrawDX11::~NativeWorldParticleDrawDX11(){Destroy();}
const char* NativeWorldParticleDrawDX11::LastDiagnostic()const{return diagnostic_?diagnostic_:geometry_.LastDiagnostic();}
HRESULT NativeWorldParticleDrawDX11::Create()
{
    diagnostic_=nullptr;if(vertices_||indices_)return Fail(E_UNEXPECTED,"Particle geometry already created");
    HRESULT hr=stream_.CreateView(NativeWorldParticleLayoutDX11(),vertices_);if(FAILED(hr))return hr;
    std::vector<std::uint16_t> indices(4096*6);for(unsigned i=0;i<4096;++i){const unsigned v=i*4,k=i*6;
        indices[k]=std::uint16_t(v);indices[k+1]=std::uint16_t(v+1);indices[k+2]=std::uint16_t(v+2);
        indices[k+3]=std::uint16_t(v+3);indices[k+4]=std::uint16_t(v+2);indices[k+5]=std::uint16_t(v+1);}
    hr=geometry_.CreateIndexBuffer(indices.data(),unsigned(indices.size()),indices_);if(FAILED(hr))stream_.ReleaseView(vertices_);return hr;
}
void NativeWorldParticleDrawDX11::ResetBegin()
{
    if(mapped_){stream_.Unlock(0,24);mapped_=false;}
    stream_.ReleaseView(vertices_);
}
HRESULT NativeWorldParticleDrawDX11::ResetEnd()
{
    diagnostic_=nullptr;if(vertices_||!indices_)return Fail(E_UNEXPECTED,"Particle reset requires detached view and retained QuadIB");
    return stream_.CreateView(NativeWorldParticleLayoutDX11(),vertices_);
}
void NativeWorldParticleDrawDX11::Destroy(){ResetBegin();geometry_.DestroyIndexBuffer(indices_);}
HRESULT NativeWorldParticleDrawDX11::Lock(std::uint32_t count,std::uint32_t& offset,void*& vertices)
{
    diagnostic_=nullptr;vertices=nullptr;if(!vertices_||mapped_)return Fail(E_UNEXPECTED,"Particle Lock requires a live unmapped view");
    const HRESULT hr=stream_.Lock(count,24,offset,vertices);if(SUCCEEDED(hr))mapped_=true;return hr;
}
HRESULT NativeWorldParticleDrawDX11::Unlock(std::uint32_t count)
{
    if(!mapped_)return Fail(E_UNEXPECTED,"Particle Unlock without Lock");
    const HRESULT hr=stream_.Unlock(count,24);if(SUCCEEDED(hr))mapped_=false;return hr;
}
HRESULT NativeWorldParticleDrawDX11::Draw(const NativeWorldDrawDX11& prepared,std::uint32_t offset,std::uint32_t count,std::uint32_t cull)
{
    diagnostic_=nullptr;if(!vertices_||!indices_||mapped_||!count||count%4||cull<1||cull>3||
        count/4>(std::numeric_limits<std::uint32_t>::max)()/6||offset>std::uint32_t((std::numeric_limits<std::int32_t>::max)()))
        return Fail(E_INVALIDARG,"Invalid source particle batch");
    auto draw=prepared;draw.vertices=vertices_;draw.indices=indices_;draw.base_vertex=std::int32_t(offset);
    draw.first_index=0;draw.index_count=count/4*6;
    HRESULT hr=geometry_.RestoreSourceCull(cull);if(SUCCEEDED(hr))hr=geometry_.Draw(draw);
    const HRESULT restore=geometry_.RestoreSourceCull(3);return FAILED(hr)?hr:restore;
}
