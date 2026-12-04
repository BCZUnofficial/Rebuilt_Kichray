#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include <utility>
#include "NativeTextureLoadMetrics.h"

// Source-file decoding only. This header has no engine or graphics dependency.
namespace native_resource_data
{
typedef std::uint32_t U32;
inline U32 Read32(const unsigned char* p)
{ return U32(p[0]) | U32(p[1])<<8 | U32(p[2])<<16 | U32(p[3])<<24; }
inline std::string Lower(std::string s)
{ for (size_t i=0;i<s.size();++i) s[i]=char(std::tolower(static_cast<unsigned char>(s[i]))); return s; }
inline std::string TextureName(std::string s)
{
    const size_t p=s.find_last_of('.');
    if (p!=std::string::npos) {
        const std::string ext=Lower(s.substr(p));
        if (ext==".tga" || ext==".dds" || ext==".bmp" || ext==".ogm") s.resize(p);
    }
    return s;
}
inline std::vector<std::string> TextureList(const char* s)
{
    std::vector<std::string> result; std::string item;
    if (!s) s="$null";
    for (;*s;++s) {
        if (*s==',') { result.push_back(TextureName(Lower(item))); item.clear(); }
        else item+=*s;
    }
    if (!item.empty()) result.push_back(TextureName(Lower(item)));
    return result;
}
struct Property { U32 type=0, value=0; std::string text; };
struct Material
{
    std::string name, class_id;
    U32 version=0;
    std::map<std::string,Property> properties;
    U32 Number(const char* key,U32 fallback)const
    { auto i=properties.find(key); return i==properties.end()?fallback:i->second.value; }
    std::string Text(const char* key,const char* fallback)const
    { auto i=properties.find(key); return i==properties.end()?fallback:i->second.text; }
};
inline bool ParseMaterial(const unsigned char* b,size_t size,Material& out,std::string& error)
{
    if (size<176) {error="short blender descriptor";return false;}
    out.class_id.assign(reinterpret_cast<const char*>(b),8);
    const void* end=std::memchr(b+8,0,128);
    if (!end) {error="unterminated blender name";return false;}
    out.name.assign(reinterpret_cast<const char*>(b+8),static_cast<const unsigned char*>(end)-(b+8));
    out.version=b[172]|U32(b[173])<<8;
    size_t p=176;
    while (p<size) {
        if (size-p<4) {error="short property type";return false;}
        Property prop;prop.type=Read32(b+p);p+=4;
        end=std::memchr(b+p,0,size-p);
        if (!end) {error="unterminated property label";return false;}
        std::string label(reinterpret_cast<const char*>(b+p),static_cast<const unsigned char*>(end)-(b+p));
        p=static_cast<const unsigned char*>(end)-b+1;
        size_t n=0;
        switch (prop.type) {
        case 0: continue;
        case 1:case 2:case 3:case 9:case 10:n=64;break;
        case 4:case 5:n=12;break;
        case 6:n=4;break;
        case 7:
            if (size-p<8 || Read32(b+p+4)>(size-p-8)/68) {error="short token property";return false;}
            n=8+size_t(Read32(b+p+4))*68;break;
        default:error="unsupported property type";return false;
        }
        if (n>size-p) {error="short property value";return false;}
        prop.value=Read32(b+p);
        if (prop.type==1||prop.type==2||prop.type==3||prop.type==9||prop.type==10) {
            end=std::memchr(b+p,0,n);
            if (!end) {error="unterminated property string";return false;}
            prop.text.assign(reinterpret_cast<const char*>(b+p),static_cast<const unsigned char*>(end)-(b+p));
        }
        out.properties[label]=prop;p+=n;
    }
    return true;
}
inline bool ParseLibrary(const unsigned char* b,size_t size,std::map<std::string,Material>& out,std::string& error)
{
    size_t p=0; bool found=false;
    while (p<size) {
        if (size-p<8) {error="short shader library chunk";return false;}
        U32 id=Read32(b+p),n=Read32(b+p+4);p+=8;
        if (n>size-p) {error="shader library chunk exceeds file";return false;}
        if (id==2) {
            found=true;size_t q=p,stop=p+n;
            while (q<stop) {
                if (stop-q<8) {error="short blender chunk";return false;}
                U32 bytes=Read32(b+q+4);q+=8;
                if (bytes>stop-q) {error="blender chunk exceeds file";return false;}
                Material material;
                if (!ParseMaterial(b+q,bytes,material,error)) return false;
                out[material.name]=material;q+=bytes;
            }
        }
        p+=n;
    }
    if (!found) error="shader library has no blender chunk";
    return found;
}
enum ImageFormat { BC1,BC2,BC3,RGBA8,BGR565,BGRA5551,BGRA4444,RGBA32F };
struct ImageLevel { U32 width=0,height=0,row_pitch=0;std::vector<unsigned char> bytes; };
struct Image { U32 width=0,height=0,mips=0,faces=0;ImageFormat format=RGBA8;std::vector<ImageLevel> levels; };
inline std::uint64_t PayloadBytes(const std::vector<ImageLevel>& levels)
{std::uint64_t total=0;for(const auto& level:levels)total+=level.bytes.size();return total;}
inline std::uint64_t PayloadBytes(const Image& image){return PayloadBytes(image.levels);}
inline std::uint64_t MetricsPayload(LoadMetrics* m,const Image& image){return m?PayloadBytes(image):0;}
inline std::uint64_t MetricsPayload(LoadMetrics* m,const std::vector<ImageLevel>& levels){return m?PayloadBytes(levels):0;}
inline unsigned char Channel(U32 pixel,U32 mask,unsigned char fallback)
{
    if (!mask) return fallback;
    unsigned shift=0;while (!(mask&1)) {++shift;mask>>=1;}
    const U32 value=(pixel>>shift)&mask;
    return static_cast<unsigned char>((std::uint64_t(value)*255+mask/2)/mask);
}
inline bool ParseDDS(const unsigned char* b,size_t size,U32 skip,Image& out,std::string& error,LoadMetrics* metrics=nullptr)
{
    if (size<128 || Read32(b)!=0x20534444 || Read32(b+4)!=124 || Read32(b+76)!=32)
    {error="not a DDS image";return false;}
    const U32 width=Read32(b+16),height=Read32(b+12),flags=Read32(b+80),code=Read32(b+84);
    U32 mips=std::max<U32>(1,Read32(b+28));
    if (!width||!height||width>16384||height>16384||mips>15) {error="invalid DDS extent/mips";return false;}
    const U32 caps=Read32(b+112);const U32 faces=(caps&0x200)?6:1;
    if ((caps&0x200) && (caps&0xfc00)!=0xfc00) {error="incomplete DDS cube";return false;}
    if (caps&0x200000) {error="volume DDS is outside startup texture contract";return false;}
    U32 block=0,bits=Read32(b+88);ImageFormat format=RGBA8;bool raw_numeric=false;
    // The selected R2 D3D9 sampler reads A8 as (0,0,0,alpha), not luminance.
    // Expand through the existing RGBA8 path without changing the alpha byte.
    const bool alpha_only=(flags&2)&&!(flags&(0x40|0x20000))&&bits==8&&Read32(b+92)==0&&
        Read32(b+96)==0&&Read32(b+100)==0&&Read32(b+104)==255;
    if (flags&4) {
        if (code==0x31545844) {format=BC1;block=8;}
        else if (code==0x33545844) {format=BC2;block=16;}
        else if (code==0x35545844) {format=BC3;block=16;}
        // Authored D3DFMT_A32B32G32R32F DDS stores four little-endian IEEE floats
        // in R,G,B,A order. Preserve all bits; the header RGBBitCount is zero.
        else if (code==116) {format=RGBA32F;bits=128;raw_numeric=true;}
        else {error="unsupported DDS FourCC";return false;}
    } else if (!alpha_only&&(!(flags&0x40) || (bits!=16&&bits!=24&&bits!=32))) {error="unsupported DDS pixel format";return false;}
    if (!block&&bits==16) {
        const U32 r=Read32(b+92),g=Read32(b+96),blue=Read32(b+100),a=Read32(b+104);
        if(r==0xf800&&g==0x7e0&&blue==0x1f&&a==0)format=BGR565;
        else if(r==0x7c00&&g==0x3e0&&blue==0x1f&&a==0x8000)format=BGRA5551;
        else if(r==0xf00&&g==0xf0&&blue==0xf&&a==0xf000)format=BGRA4444;
        else {error="unsupported packed DDS masks";return false;}
    }
    skip=std::min(skip,mips-1);out=Image();out.faces=faces;out.format=format;out.mips=mips-skip;
    out.width=std::max<U32>(1,width>>skip);out.height=std::max<U32>(1,height>>skip);
    PayloadScope output_payload(metrics);
    size_t p=128;
    for (U32 face=0;face<faces;++face) for (U32 mip=0;mip<mips;++mip) {
        U32 w=std::max<U32>(1,width>>mip),h=std::max<U32>(1,height>>mip);
        const U32 row=block?std::max<U32>(1,(w+3)/4)*block:w*(bits/8);
        const U32 rows=block?std::max<U32>(1,(h+3)/4):h;
        // Check before multiplying: a 16384x16384 RGBA32F mip is 4GiB,
        // which must not wrap size_t to zero in the Win32 engine.
        if (size_t(row)>(size-p)/rows) {error="truncated DDS mip";return false;}
        const size_t bytes=size_t(row)*rows;
        if (mip>=skip) {
            ImageLevel level;level.width=w;level.height=h;level.row_pitch=(block||bits==16||raw_numeric)?row:w*4;
            if (block||bits==16||raw_numeric){level.bytes.assign(b+p,b+p+bytes);Copied(metrics,bytes);}
            else {
                level.bytes.resize(size_t(w)*h*4);
                for (size_t i=0;i<size_t(w)*h;++i) {
                    U32 pixel=0;for (U32 j=0;j<bits/8;++j) pixel|=U32(b[p+i*(bits/8)+j])<<(8*j);
                    level.bytes[i*4+0]=Channel(pixel,Read32(b+92),0);
                    level.bytes[i*4+1]=Channel(pixel,Read32(b+96),0);
                    level.bytes[i*4+2]=Channel(pixel,Read32(b+100),0);
                    level.bytes[i*4+3]=Channel(pixel,Read32(b+104),255);
                }
            }
            PayloadScope level_payload(metrics,level.bytes.size());
            out.levels.push_back(std::move(level));level_payload.Set(0);
            output_payload.Set(MetricsPayload(metrics,out));
        }
        p+=bytes;
    }
    return true;
}
}
