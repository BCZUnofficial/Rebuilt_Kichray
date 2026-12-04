#pragma once
#include "xrPool.h"
#include "xrRender/DetailFormat.h"
#include "NativeDetailModel.h"
#include "Frustum.h"
#include "vis_common.h"
#include "xrXRC.h"

class NativeDetailManager;

// Stable owner supplied by the native frame/level adapter. Calls occur at the
// original shader.create/destroy, hw_Load/Unload and hw_Render positions.
// The render bridge packs the visible instances in slot order and clears only
// the outer visibility list after drawing each model/variant.
class INativeDetailRender
{
public:
    virtual ~INativeDetailRender() {}
    virtual void CreateMaterial(NativeDetailModel&,const char* shader,const char* texture)=0;
    virtual void DestroyMaterial(NativeDetailModel&)=0;
    virtual void LoadModels(NativeDetailManager&)=0;
    virtual void UnloadModels(NativeDetailManager&)=0;
    virtual void Render(NativeDetailManager&)=0;
};

struct NativeDetailSourceCaps
{
    u32 vertex_cache,geometry_major;
};

class INativeDetailHost
{
public:
    enum Timer { Cache,Visibility,Rendering };
    virtual ~INativeDetailHost() {}
    virtual bool Alive(const NativeDetailManager&) const=0;
    virtual bool Enabled() const=0;
    virtual u32 Frame() const=0;
    virtual const Fvector& Camera() const=0;
    virtual Fmatrix& FullTransform()=0; // source CFrustum API takes non-const ref
    virtual float ProjectionPixels(Fvector& cameraDirection) const=0;
    virtual float DiscardSSA() const=0;
    virtual float Density() const=0;
    virtual float WindStrength() const=0;
    virtual float Setting(const char* key) const=0; // source [details] section
    virtual int Random(int minimum,int maximum)=0; // original global RNG
    virtual bool Visible(vis_data&)=0;             // native HOM, same cache
    virtual const CDB::MODEL* CollisionModel() const=0;
    virtual const CDB::TRI* CollisionTris() const=0;
    virtual const Fvector* CollisionVertices() const=0;
    virtual void Begin(Timer)=0;
    virtual void End(Timer)=0;
};

class NativeDetailManager
{
    INativeDetailHost& host_;
    INativeDetailRender& render_;
public:
    enum { near_distance=60,max_decompress=7,size=32,cache1_count=4,cache1_line=size*2/cache1_count,
           max_objects=64,obj_in_slot=4,cache_line=size+1+size,cache_size=cache_line*cache_line };
    struct SlotItem {
        float scale,scale_calculated;
        Fmatrix mRotY;
        u32 vis_ID;
        float c_hemi,c_sun;
    };
    typedef xr_vector<SlotItem*> SlotItemVec;
    typedef SlotItemVec::iterator SlotItemVecIt;
    struct SlotPart {u32 id;SlotItemVec items,r_items[3];};
    enum SlotType { stReady=0,stPending,stFORCEDWORD=0xffffffff };
    struct Slot {
        u32 empty:1,type:1,frame:30;
        int sx,sz;
        vis_data vis;
        SlotPart G[obj_in_slot];
        Slot(){frame=0;empty=1;type=stReady;sx=sz=0;vis.clear();}
    };
    struct CacheSlot1 {
        u32 empty;
        vis_data vis;
        Slot** slots[cache1_count*cache1_count];
        CacheSlot1(){empty=1;vis.clear();}
    };
    typedef xr_vector<xr_vector<SlotItemVec*> > vis_list;
    typedef svector<NativeDetailModel*,max_objects> DetailVec;
    typedef DetailVec::iterator DetailIt;
    typedef poolSS<SlotItem,4096> PSS;
    struct SSwingValue {
        float rot1,rot2,amp1,amp2,speed;
        void lerp(const SSwingValue&,const SSwingValue&,float);
    };
    const NativeDetailSourceCaps source_caps;
    int dither[16][16];
    SSwingValue swing_desc[2],swing_current;
    IReader* dtFS;
    DetailHeader dtH;
    DetailSlot* dtSlots;
    DetailSlot DS_empty;
    DetailVec objects;
    vis_list m_visibles[3];
    xrXRC xrc;
    CacheSlot1 cache_level1[cache1_line][cache1_line];
    Slot* cache[cache_line][cache_line];
    svector<Slot*,cache_size> cache_task;
    Slot cache_pool[cache_size];
    int cache_cx,cache_cz;
    PSS poolSI;
    int draw_distance=near_distance; // Snapshot on the main thread before frame tasks.
    struct FarMesh {u32 vertices,triangles;};
    FarMesh far_mesh[max_objects]={};
private:
    enum { far_tile_slots=8 };
    struct FarItem {SlotItem* instance; u32 model:31,use_lod:1; float rank;};
    struct FarTile {
        vis_data bounds;
        xr_vector<FarItem> items;
        bool populated=false;
        FarTile(){bounds.clear();}
    };
    typedef std::pair<int,int> FarCoord;
    xr_map<FarCoord,FarTile> far_tiles;
    SlotItemVec far_visible[max_objects];
    SlotItemVec far_lod_visible[max_objects];
    PSS far_pool;
    FarCoord far_min,far_max;
    bool far_active=false;
    float far_padding=0.f;
    void DescribeFarTile(FarTile&,int,int);
    void PopulateFarTile(FarTile&,int,int);
    void UpdateFarVisible(CFrustum&,const Fvector&);
    void ClearFar();
    void AssignSlot(Slot&,int,int);
public:
    xrCriticalSection MT;
    volatile u32 m_frame_calc,m_frame_rendered;

    NativeDetailManager(INativeDetailHost&,INativeDetailRender&,const NativeDetailSourceCaps&);
    ~NativeDetailManager();
    bool UseVS() const {return source_caps.geometry_major>=1;}
    INativeDetailHost& Host(){return host_;}
    void Load();
    void Unload();
    void Render();
    u32 FarLodCount(u32 model) const
    {
        const auto& visible=m_visibles[0][model];
        const auto& lod=far_lod_visible[model];
        return !visible.empty() && visible.back()==&lod ? u32(lod.size()) : 0;
    }
    void UpdateVisibleM();
    void __stdcall MT_CALC();
    void MT_SYNC(){if(m_frame_calc==host_.Frame())return;MT_CALC();}
    DetailSlot& QueryDB(int sx,int sz);
    void cache_Initialize();
    void cache_Update(int sx,int sz,Fvector& view,int limit);
    void cache_Task(int gx,int gz,Slot*);
    Slot* cache_Query(int sx,int sz);
    void cache_Decompress(Slot*,bool distant=false);
    BOOL cache_Validate();
    int cg2w_X(int x){return cache_cx-size+x;}
    int cg2w_Z(int z){return cache_cz-size+(cache_line-1-z);}
    int w2cg_X(int x){return x-cache_cx+size;}
    int w2cg_Z(int z){return cache_cz-size+(cache_line-1-z);}
private:
    NativeDetailManager(const NativeDetailManager&)=delete;
    NativeDetailManager& operator=(const NativeDetailManager&)=delete;
};

// Native frame owner must remove/wait parallel MT_CALC callbacks before Unload
// and destruction. Host and render consumer outlive this manager and models.
// Initial frame counters and the otherwise-uninitialized out-of-map slot are
// explicitly zeroed. Differential tests compare defined source states, not UB.
