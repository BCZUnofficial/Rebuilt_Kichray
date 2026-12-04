#pragma once
#include "NativeWallmarkMaterial.h"
#include "Frustum.h"
#include "xrXRC.h"
#include "FVF.h"

class CKinematics;
class CSkeletonWallmark;

class INativeWallmarkHost
{
public:
    virtual ~INativeWallmarkHost(){}
    virtual Fmatrix& View()=0;
    virtual Fmatrix& Projection()=0;
    virtual const Fvector& CameraPosition()const=0;
    virtual const Fvector& CameraDirection()const=0;
    virtual const Fvector& CameraTop()const=0;
    virtual float TimeDelta()const=0;
    virtual u32 Frame()const=0;
    virtual float TTL()const=0;
    virtual float ProjectionShift()const=0;
    virtual float ViewShift()const=0;
    virtual float DiscardSSA()const=0;
    virtual bool Enabled()const=0; // source g_r
    virtual bool NormalPhase()const=0;
    virtual bool HUD()const=0;
    virtual bool SphereVisible(const Fvector&,float)=0; // source ViewBase
    virtual float Random(float minimum,float maximum)=0;
    virtual const CDB::MODEL* CollisionModel()const=0;
    virtual CDB::TRI* CollisionTris()const=0;
    virtual NativeWallmarkMaterialRef SkeletonMaterial(const CSkeletonWallmark&)=0;
    virtual void AddSkeleton(CKinematics&,const Fmatrix*,const Fvector&,const Fvector&,
                             NativeWallmarkMaterialRef,float)=0;
    virtual void BeginStats()=0;
    virtual void EndStats()=0;
    virtual u32& StaticCount()=0;
    virtual u32& DynamicCount()=0;
    virtual u32& TriangleCount()=0;
    virtual void RenderLevelWallmarks()=0;
};

// FVF::LIT is only the shared source CPU vertex record (24B), not a GPU handle.
// The native renderer owns the matching view into the shared world byte ring.
// All callbacks are mandatory. Unlock is called even for an empty batch.
class INativeWallmarkRender
{
public:
    virtual ~INativeWallmarkRender(){}
    virtual void Create()=0;
    virtual void Destroy()=0;
    virtual FVF::LIT* Lock(u32 vertex_count,u32& offset)=0;
    virtual void Unlock(u32 written_vertices)=0;
    virtual void Draw(const NativeWallmarkMaterialRef&,u32 offset,u32 triangles,bool suppress_cull)=0;
    virtual void World(const Fmatrix&)=0;
    virtual void View(const Fmatrix&)=0;
    virtual void Projection(const Fmatrix&)=0;
};

namespace NativeWallmarksData {struct Slot;}
class NativeWallmarks
{
public:
    typedef NativeWallmarksData::Slot wm_slot;
    struct static_wallmark{Fsphere bounds;xr_vector<FVF::LIT> verts;float ttl;};
    DEFINE_VECTOR(static_wallmark*,StaticWMVec,StaticWMVecIt);
    DEFINE_VECTOR(wm_slot*,WMSlotVec,WMSlotVecIt);
private:
    INativeWallmarkHost& host_;
    INativeWallmarkRender& render_;
    StaticWMVec static_pool;
    WMSlotVec marks;
    Fvector sml_normal;
    CFrustum sml_clipper;
    sPoly sml_poly_dest,sml_poly_src;
    xrXRC xrc;
    CDB::Collector sml_collector;
    xr_vector<u32> sml_adjacency;
    xrCriticalSection lock;
    wm_slot* FindSlot(NativeWallmarkMaterialRef);
    wm_slot* AppendSlot(NativeWallmarkMaterialRef);
    void BuildMatrix(Fmatrix&,float,const Fvector&);
    void RecurseTri(u32,Fmatrix&,static_wallmark&);
    void AddWallmark_internal(CDB::TRI*,const Fvector*,const Fvector&,NativeWallmarkMaterialRef,float);
    static_wallmark* static_wm_allocate();
    void static_wm_render(static_wallmark*,FVF::LIT*&);
    void static_wm_destroy(static_wallmark*);
    void BeginStream(u32&,FVF::LIT*&,FVF::LIT*&);
    void FlushStream(NativeWallmarkMaterialRef,u32&,FVF::LIT*&,FVF::LIT*&,BOOL);
public:
    NativeWallmarks(INativeWallmarkHost&,INativeWallmarkRender&);
    ~NativeWallmarks();
    void AddStaticWallmark(CDB::TRI*,const Fvector*,const Fvector&,NativeWallmarkMaterialRef,float);
    void AddSkeletonWallmark(intrusive_ptr<CSkeletonWallmark>);
    void AddSkeletonWallmark(const Fmatrix*,CKinematics*,NativeWallmarkMaterialRef&,const Fvector&,const Fvector&,float);
    void Render();
    void clear();
private:
    NativeWallmarks(const NativeWallmarks&)=delete;
    NativeWallmarks& operator=(const NativeWallmarks&)=delete;
};
