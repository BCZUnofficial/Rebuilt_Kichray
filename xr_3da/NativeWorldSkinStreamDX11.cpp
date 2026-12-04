#include "stdafx.h"
#include "NativeWorldSkinStreamDX11.h"
#include "SkeletonX.h"

HRESULT NativeWorldSkinStreamDX11::Create()
{
    if(buffer_)return E_UNEXPECTED;
    static_assert(sizeof(vertRender)==32,"SoC software skin vertex ABI");
    using T=NativeWorldVertexTypeDX11;using S=NativeWorldSemanticDX11;
    const NativeWorldVertexElementDX11 elements[]={{0,T::Float3,S::Position,0},{12,T::Float3,S::Normal,0},{24,T::Float2,S::Texcoord,0}};
    return stream_.CreateView({elements,3,sizeof(vertRender)},buffer_);
}
vertRender* NativeWorldSkinStreamDX11::Lock(u32 count,u32 stride,u32& offset)
{
    R_ASSERT(stride==sizeof(vertRender));void* data=nullptr;
    R_CHK(stream_.Lock(count,stride,offset,data));return static_cast<vertRender*>(data);
}
void NativeWorldSkinStreamDX11::Unlock(u32 count,u32 stride)
{
    R_ASSERT(stride==sizeof(vertRender));R_CHK(stream_.Unlock(count,stride));
}
