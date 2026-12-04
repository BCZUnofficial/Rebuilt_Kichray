#pragma once
#include "Frustum.h"
#include "render.h"
#include "vis_common.h"
#include "xrXRC.h"
#include "NativeSceneRaster.h"
#include "NativeSceneTraversal.h"

namespace native_scene_visibility
{
// Engine bridge only. Uses the original engine frame/camera/RNG and timing sinks.
// No GPU state or legacy renderer is exposed. Host outlives Hom/portal traversal.
class VisibilityHost
{
public:
    virtual ~VisibilityHost() {}
    virtual u32 Frame() const=0;
    virtual const Fvector& Camera() const=0;
    virtual Fmatrix& FullTransform()=0;
    virtual bool MainMenuActive() const=0;
    virtual int Random(int minimum,int maximum)=0;
    virtual void BeginHOM()=0;
    virtual void EndHOM()=0;
};
class Hom
{
    VisibilityHost& host_;
    xrXRC xrc;
    CDB::MODEL* m_pModel;
    occTri* m_pTris;
    BOOL bEnabled;
    Fmatrix m_xform,m_xform_01;
    xrCriticalSection MT;
    volatile u32 MT_frame_rendered;
    occRasterizer Raster;
#ifdef DEBUG
    u32 tris_in_frame_visible,tris_in_frame;
#endif
    void Render_DB(CFrustum& base);
    static void SyncRaster(void* context);
    Hom(const Hom&)=delete;
    Hom& operator=(const Hom&)=delete;
public:
    explicit Hom(VisibilityHost& host);
    ~Hom();
    void Load();
    void Unload();
    void Render(CFrustum& base);
    void Enable();
    void Disable();
    bool Enabled()const{return bEnabled!=FALSE;}
    void MT_SYNC();
    void MT_RENDER();
    BOOL visible(vis_data& vis);
    BOOL visible(Fbox3& box);
    BOOL visible(Fbox2& box,float depth);
    BOOL visible(sPoly& polygon);
};

class Sector;
class PortalTraversal;
class PortalScene;
struct Scissor: Fbox2 {float depth;};
class Portal : public IRender_Portal
{
    svector<Fvector,8> poly;
    Sector *pFace,*pBack;
public:
    Fplane P;Fsphere S;u32 marker;BOOL bDualRender;
    Portal():pFace(0),pBack(0),marker(u32(-1)),bDualRender(FALSE) {}
    void Setup(Fvector* vertices,int count,Sector* face,Sector* back);
    svector<Fvector,8>& getPoly(){return poly;}
    Sector* Back(){return pBack;}Sector* Front(){return pFace;}
    Sector* getSector(Sector* from){return from==pFace?pBack:pFace;}
    Sector* getSectorFacing(const Fvector& v){return P.classify(v)>0?pFace:pBack;}
    Sector* getSectorBack(const Fvector& v){return P.classify(v)>0?pBack:pFace;}
};
class Sector : public IRender_Sector
{
public:
    u32 id;
    native_scene::VisualId visual;
    xr_vector<Portal*> portals;
    xr_vector<CFrustum> r_frustums;
    xr_vector<Scissor> r_scissors;
    Scissor r_scissor_merged;
    u32 r_marker;
    Sector():id(u32(-1)),visual(native_scene::NoVisual),r_marker(u32(-1)) {}
    void load(IReader& reader,PortalScene& scene,bool dedicated);
    void traverse(PortalTraversal& traversal,CFrustum& frustum,Scissor& scissor);
};
struct FadeVertex {Fvector position;u32 color;};
class PortalTraversal
{
public:
    enum {VQ_HOM=1,VQ_SSA=2,VQ_SCISSOR=4,VQ_FADE=8};
    Hom& hom;
    native_scene::Thresholds thresholds;
    u32 i_marker,i_options;
    Fvector i_vBase;
    Fmatrix i_mXFORM,i_mXFORM_01;
    Sector* i_start;
    xr_vector<Sector*> r_sectors;
    xr_vector<std::pair<Portal*,float>> f_portals;
    explicit PortalTraversal(Hom& h):hom(h),i_marker(u32(-1)),i_options(0),i_start(0) {}
    void traverse(Sector* start,CFrustum& frustum,Fvector& camera,Fmatrix& view_projection,u32 options);
    void fade_portal(Portal* portal,float ssa);
    // CPU geometry only; caller binds the native portal material in original phase.
    // Empty queue does not clear caller output, matching the source early return.
    void BuildFades(const Fvector& ambient,xr_vector<FadeVertex>& output);
};
class PortalScene
{
    xrXRC Sectors_xrc;
    const CDB::MODEL* static_model_;
    const CDB::TRI* static_tris_;
    Sector* detectSector(const Fvector& position,Fvector& direction);
    PortalScene(const PortalScene&)=delete;
    PortalScene& operator=(const PortalScene&)=delete;
public:
    xr_vector<Sector*> Sectors;
    xr_vector<Portal*> Portals;
    CDB::MODEL* rmPortals;
    Sector* pLastSector;
    Fvector vLastCameraPos;
    PortalScene():static_model_(0),static_tris_(0),rmPortals(0),pLastSector(0) {vLastCameraPos.set(0,0,0);}
    ~PortalScene(){Unload();}
    void Load(IReader* level,const CDB::MODEL* static_model,const CDB::TRI* static_tris,bool dedicated=false);
    void Unload();
    Sector* getSector(u32 id){return Sectors[id];}
    Portal* getPortal(u32 id){return Portals[id];}
    Sector* detectSector(const Fvector& position);
    void CalculateCamera(const Fvector& position);
    void PrecisePortals(const Fvector& position);
};
}
