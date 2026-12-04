#pragma once
// Immutable per-visual rain metadata. Never hash frame state or GPU addresses.
#include "NativeModelData.h"
#include <cstring>

namespace native_rain_surface
{
constexpr std::uint32_t FoliageBit=16u;
constexpr std::uint32_t SpeedMask=224u;

inline char Canonical(char c)
{
    if(c=='\\')return '/';
    return c>='A'&&c<='Z'?char(c-'A'+'a'):c;
}
inline bool Prefix(const char* value,const char* prefix)
{
    if(!value)return false;
    while(*prefix)if(!*value||Canonical(*value++)!=Canonical(*prefix++))return false;
    return true;
}
inline bool Contains(const char* value,const char* token)
{
    if(!value)return false;
    for(;*value;++value)if(Prefix(value,token))return true;
    return false;
}
inline bool Foliage(const char* vertex_shader,const char* pixel_shader,bool alpha_test,const char* base_texture)
{
    // Deferred Uber uses shader clip (_aref_) with alpha_test=false in state.
    const bool alpha_cut=alpha_test||(Prefix(pixel_shader,"deffer_")&&Contains(pixel_shader,"_aref_"));
    if(!alpha_cut)return false;
    // SoC leaf_wave is the alpha-tested moving-tree family. tree_s is Object
    // LOD and is also used by cars, rocks and furniture; it is not vegetation.
    if(Prefix(vertex_shader,"deffer_tree_")&&!Prefix(vertex_shader,"deffer_tree_s_"))return true;
    // Static forest-wall foliage uses ordinary aref_v programs. Restrict this
    // fallback to the authored vegetation texture namespace, never all aref.
    return Prefix(base_texture,"trees/")&&!Contains(base_texture,"bark")&&
        !Contains(base_texture,"spil")&&!Contains(base_texture,"trunk")&&!Contains(base_texture,"stump");
}
inline void HashWord(std::uint32_t& hash,std::uint32_t value)
{
    for(unsigned byte=0;byte<4;++byte){hash^=(value>>(byte*8))&255u;hash*=16777619u;}
}
inline void HashFloat(std::uint32_t& hash,float value)
{
    // Explicit components avoid struct padding and preserve cross-load identity.
    std::uint32_t bits=0;if(value!=0.f)std::memcpy(&bits,&value,sizeof(bits));
    HashWord(hash,bits);
}
inline void HashPoint(std::uint32_t& hash,const native_model::Float3& point)
{HashFloat(hash,point.x);HashFloat(hash,point.y);HashFloat(hash,point.z);}
inline std::uint32_t FlowSpeedClass(const native_model::VisualData& data)
{
    std::uint32_t hash=2166136261u;
    HashWord(hash,data.type);
    HashPoint(hash,data.bounds.minimum);HashPoint(hash,data.bounds.maximum);
    HashPoint(hash,data.bounds.center);HashFloat(hash,data.bounds.radius);
    // MT_TREE_ST/MT_TREE_PM store immutable placement in the OGF, including
    // Object-LOD props. Ordinary static bounds already use level coordinates.
    if(data.type==7||data.type==11)for(float value:data.tree.transform)HashFloat(hash,value);
    hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;
    return hash&7u;
}
inline std::uint32_t Flags(const char* vertex_shader,const char* pixel_shader,bool alpha_test,const char* base_texture,
    const native_model::VisualData& data)
{
    return (Foliage(vertex_shader,pixel_shader,alpha_test,base_texture)?FoliageBit:0u)|(FlowSpeedClass(data)<<5);
}
}
