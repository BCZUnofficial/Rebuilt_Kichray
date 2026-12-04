#include "NativeCPUAllocation.h"
#include "NativeWorldVertexStreamDX11.h"
#include <limits>
#include <algorithm>

NativeWorldVertexStreamDX11::~NativeWorldVertexStreamDX11() { Destroy(); }
HRESULT NativeWorldVertexStreamDX11::Create(std::uint32_t bytes)
{
    const NativeWorldVertexElementDX11 element={0,NativeWorldVertexTypeDX11::Float1,NativeWorldSemanticDX11::Position,0};
    return Create(bytes,{&element,1,4});
}
HRESULT NativeWorldVertexStreamDX11::Create(std::uint32_t bytes,const NativeWorldVertexLayoutDX11& layout)
{
    if (buffer_||!bytes) return E_INVALIDARG;
    const HRESULT hr=geometry_.CreateDynamicVertexBuffer(bytes,layout,buffer_);
    if (SUCCEEDED(hr)) { size_=bytes; position_=0; discard_id_=0; }
    return hr;
}
HRESULT NativeWorldVertexStreamDX11::CreateView(const NativeWorldVertexLayoutDX11& layout,NativeWorldVertexBufferDX11*& out)
{
    out=nullptr;if(!buffer_||locked_count_)return E_UNEXPECTED;
    NativeWorldVertexBufferDX11* view=nullptr;
    const HRESULT hr=geometry_.CreateVertexBufferView(*buffer_,layout,view);
    if(FAILED(hr))return hr;
    try {views_.push_back(view);}catch(...){geometry_.DestroyVertexBuffer(view);return E_OUTOFMEMORY;}
    out=view;return S_OK;
}
void NativeWorldVertexStreamDX11::ReleaseView(NativeWorldVertexBufferDX11*& view)
{
    const auto i=std::find(views_.begin(),views_.end(),view);
    if(i!=views_.end()){geometry_.DestroyVertexBuffer(*i);views_.erase(i);}
    view=nullptr;
}
void NativeWorldVertexStreamDX11::Destroy()
{
    for(auto*& view:views_)geometry_.DestroyVertexBuffer(view);
    views_.clear();
    geometry_.DestroyVertexBuffer(buffer_);
    size_=position_=discard_id_=locked_count_=locked_stride_=0;
}
HRESULT NativeWorldVertexStreamDX11::Flush()
{
    if (!buffer_||locked_count_) return E_UNEXPECTED;
    // Source Flush does not discard or increment the epoch yet.
    position_=size_; return S_OK;
}
HRESULT NativeWorldVertexStreamDX11::Lock(std::uint32_t count,std::uint32_t stride,std::uint32_t& offset,void*& data)
{
    data=nullptr;
    if (!buffer_||locked_count_||!count||!stride||std::uint64_t(count)*stride>size_) return E_INVALIDARG;
    const std::uint32_t vertices=size_/stride;
    const std::uint64_t aligned=std::uint64_t(position_)/stride+1;
    NativeWorldMapDX11 mode=NativeWorldMapDX11::NoOverwrite;
    // Preserve both source oddities: a one-vertex gap even at an aligned cursor,
    // and DISCARD on equality rather than only when the requested end is past it.
    if (std::uint64_t(count)+aligned>=vertices) {
        position_=0; offset=0; ++discard_id_; mode=NativeWorldMapDX11::Discard;
    } else {
        position_=static_cast<std::uint32_t>(aligned*stride);
        offset=static_cast<std::uint32_t>(aligned);
    }
    // The source publishes cursor/epoch before Lock. Preserve that on failure,
    // but never publish a successful mapped slice without a successful HRESULT.
    const HRESULT hr=geometry_.MapVertexBuffer(*buffer_,position_,std::size_t(count)*stride,mode,data);
    if (SUCCEEDED(hr)) { locked_count_=count; locked_stride_=stride; }
    return hr;
}
HRESULT NativeWorldVertexStreamDX11::Unlock(std::uint32_t count,std::uint32_t stride)
{
    if (!buffer_||!locked_count_||stride!=locked_stride_||count>locked_count_) return E_INVALIDARG;
    const HRESULT hr=geometry_.UnmapVertexBuffer(*buffer_);
    if (FAILED(hr)) return hr;
    position_+=count*stride; locked_count_=locked_stride_=0; return S_OK;
}
