#pragma once
#include "NativeSceneGraph.h"
#include "NativeWorldGeometryDX11.h"
#include <cstddef>
#include <string>

class NativeSceneEngineHost;
class NativeWorldVertexStreamDX11;
namespace native_scene {struct LodView;}

// CPU material selection and the existing draw-context constant/program owner.
// Prepare selects pass zero, as source RCache.set_Element(element,0), and fills
// only program/constants/textures. These borrowed values remain valid until the
// immediately following Draw. It must not draw, alter the LOD queue or map VB.
class INativeWorldLodDrawContextDX11
{
public:
    virtual ~INativeWorldLodDrawContextDX11() {}
    virtual native_scene::ElementId Element(native_scene::VisualId,std::uint32_t source_slot)=0;
    virtual void WorldIdentity()=0;
    // Cached source-child foliage only; no per-pixel or pointer-derived speed.
    virtual std::uint32_t RainSurfaceFlags(native_scene::VisualId){return 0;}
    virtual HRESULT Prepare(native_scene::ElementId,NativeWorldVertexBufferDX11&,
                            NativeWorldDrawDX11&,std::string& diagnostic)=0;
};

// Borrows the shared world byte ring, owns its 76-byte layout view and QuadIB.
// Ring/geometry and callback/scene owners outlive this adapter. CPU queues,
// visuals and material identities survive ResetBegin/ResetEnd unchanged.
class NativeWorldLodDrawDX11
{
public:
    NativeWorldLodDrawDX11(NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldLodDrawDX11();
    NativeWorldLodDrawDX11(const NativeWorldLodDrawDX11&)=delete;
    NativeWorldLodDrawDX11& operator=(const NativeWorldLodDrawDX11&)=delete;
    HRESULT Create();
    void Destroy();
    void ResetBegin();
    HRESULT ResetEnd();
    // The world ring owner flushes once per frame; this borrower never flushes.
    // For material/program prewarm. Borrowed until Destroy/ResetBegin; never
    // retain a binding or mapped pointer across that lifetime boundary.
    NativeWorldVertexBufferDX11* BorrowedVertexBuffer() const;
    HRESULT Render(NativeSceneEngineHost&,INativeWorldLodDrawContextDX11&,
                   bool setup_zb=true,bool clear=true);
    const char* LastDiagnostic() const;
private:
    // Engine bridge only: borrowed source data/callbacks, no engine objects in
    // the exception-enabled draw implementation. Queue access copies an object
    // representation; the bridge verifies the actual engine record's layout.
    struct Source
    {
        struct Item {native_scene::VisualId visual;float distance_squared,ssa;};
        struct Queue
        {
            const unsigned char* data=nullptr;std::size_t count=0;
            std::size_t size() const {return count;}
            Item operator[](std::size_t) const;
        } queue;
        void* owner=nullptr;
        native_scene::Vec3 camera={};float lod_a=0,lod_b=0;
        HRESULT (*read_lod)(void*,native_scene::VisualId,native_scene::LodView&,const char*&)=nullptr;
        int (*floor)(float)=nullptr;
        void (*clear_lods)(void*)=nullptr;
        void (*draw_statistics)(std::uint32_t,std::uint32_t)=nullptr;
        void (*lod_statistics)(std::uint32_t)=nullptr;
    };
    HRESULT RenderSource(Source&,INativeWorldLodDrawContextDX11&,bool,bool);
    struct Impl;Impl* impl_;
};
