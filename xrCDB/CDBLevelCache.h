#pragma once
#include "CDBLevelFile.h"
#include <float.h>
#include <xmmintrin.h>

namespace CDB
{
struct BuildCache
{
    string_path path;
    char source[65]; // SHA-256 of the entire uncompressed level.cform
};
}

namespace cform_cache
{
using namespace Opcode;

inline bool ModelKey(const CDB::BuildCache& input,const Fvector* verts,u32 nv,
                     const CDB::TRI* tris,u32 nt,char (&key)[65])
{
    // Bump the builder revision when changing OPCODE splitting or box arithmetic.
    // MT construction uses m64r; the synchronous builder normally uses m24r.
    const u32 builder[]={version,1,sizeof(void*),sizeof(float),sizeof(Fvector),sizeof(CDB::TRI),
        SPLIT_COMPLETE | SPLIT_SPLATTERPOINTS | SPLIT_GEOMCENTER,_MSC_FULL_VER,nv,nt,
        _controlfp(0,0) & (_MCW_PC|_MCW_RC|_MCW_DN),
        IsProcessorFeaturePresent(PF_XMMI_INSTRUCTIONS_AVAILABLE) ? (_mm_getcsr() & 0xe040u) : 0};
    const Span parts[]={{builder,sizeof(builder)},{input.source,64},
        {verts,size_t(nv)*sizeof(*verts)},{tris,size_t(nt)*sizeof(*tris)}};
    return Key(parts,4,key);
}

inline uintptr_t Decode(u32 value,AABBNoLeafNode* nodes)
{
    return (value&1u) ? uintptr_t(value) : reinterpret_cast<uintptr_t>(nodes+(value>>1));
}

inline bool Restore(void* result,const unsigned char* records,u32 count)
{
    OPCODE_Model* model=xr_new<OPCODE_Model>();
    if (!model) return false;
    AABBNoLeafNode* nodes=model->CreateNoLeafNodes(count);
    if (!nodes) { xr_delete(model); return false; }
    // Bounds, links, uniqueness and recursion depth are already validated.
    for (u32 i=0;i<count;++i) {
        Record r;
        memcpy(&r,records+size_t(i)*sizeof(r),sizeof(r));
        nodes[i].mData=Decode(r.positive,nodes);
        nodes[i].mData2=Decode(r.negative,nodes);
        nodes[i].mAABB.mCenter.Set(r.center[0],r.center[1],r.center[2]);
        nodes[i].mAABB.mExtents.Set(r.extents[0],r.extents[1],r.extents[2]);
    }
    *static_cast<OPCODE_Model**>(result)=model;
    return true;
}

inline u32 Encode(uintptr_t value,const AABBNoLeafNode* nodes)
{
    if (value&1u) return u32(value);
    return u32(reinterpret_cast<const AABBNoLeafNode*>(value)-nodes)<<1;
}

inline void Store(const void* raw,unsigned char* records,u32 count)
{
    const auto* nodes=static_cast<const AABBNoLeafNode*>(raw);
    for (u32 i=0;i<count;++i) {
        const auto& box=nodes[i].mAABB;
        const Record r={{box.mCenter.x,box.mCenter.y,box.mCenter.z},
                        {box.mExtents.x,box.mExtents.y,box.mExtents.z},
                        Encode(nodes[i].mData,nodes),Encode(nodes[i].mData2,nodes)};
        memcpy(records+size_t(i)*sizeof(r),&r,sizeof(r));
    }
}
}
