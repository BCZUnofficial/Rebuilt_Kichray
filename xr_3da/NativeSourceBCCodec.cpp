#include "NativeCPUAllocation.h"
#include "NativeSourceBCCodec.h"
#include <algorithm>
#include "SourceBC/BC.h"

namespace native_source_bc
{
void Decode(unsigned kind, const unsigned char* block, Pixel* pixels)
{
    DirectX::XMVECTOR values[16];
    if(kind==1) DirectX::NativeSource35DecodeBC1(values,block);
    else if(kind==2) DirectX::NativeSource35DecodeBC2(values,block);
    else DirectX::NativeSource35DecodeBC3(values,block);
    for(unsigned i=0;i<16;++i)
        DirectX::XMStoreFloat4(reinterpret_cast<DirectX::XMFLOAT4*>(pixels+i),values[i]);
}
void Encode(unsigned kind, const Pixel* pixels, bool dither, unsigned char* block)
{
    DirectX::XMVECTOR values[16];
    for(unsigned i=0;i<16;++i)
        values[i]=DirectX::XMLoadFloat4(reinterpret_cast<const DirectX::XMFLOAT4*>(pixels+i));
    const unsigned flags=dither ? DirectX::BC_FLAGS_DITHER_RGB|DirectX::BC_FLAGS_DITHER_A : 0;
    if(kind==1) DirectX::NativeSource35EncodeBC1(block,values,.5f,flags);
    else if(kind==2) DirectX::NativeSource35EncodeBC2(block,values,flags);
    else DirectX::NativeSource35EncodeBC3(block,values,flags);
}
}
