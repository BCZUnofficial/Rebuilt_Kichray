#include "stdafx.h"
#include "NativeParticleGroup.h"
#include "NativeParticleEffect.h"
#include "NativeSceneEngineHost.h"
#include "NativeShadowStaticPlan.h"
#include "NativeSceneSchedule.h"
#include "NativeVisual.h"
#include "FHierrarhyVisual.h"
#include "SkeletonCustom.h"
#include "IRenderable.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "CustomHUD.h"
#include "xr_object.h"
#include "Environment.h"
#include <cstring>

u32 NativeSceneVisibilityContext::Frame() const{return Device.dwFrame;}
const Fvector& NativeSceneVisibilityContext::Camera() const{return Device.vCameraPosition;}
Fmatrix& NativeSceneVisibilityContext::FullTransform(){return Device.mFullTransform;}
bool NativeSceneVisibilityContext::MainMenuActive() const
{return g_pGamePersistent->m_pMainMenu&&g_pGamePersistent->m_pMainMenu->IsActive();}
int NativeSceneVisibilityContext::Random(int a,int b){return ::Random.randI(a,b);}
void NativeSceneVisibilityContext::BeginHOM(){Device.Statistic->RenderCALC_HOM.Begin();}
void NativeSceneVisibilityContext::EndHOM(){Device.Statistic->RenderCALC_HOM.End();}

namespace
{
native_scene::Vec3 CPUVector(const Fvector& v){return {v.x,v.y,v.z};}
Fvector EngineVector(const native_scene::Vec3& v){Fvector r;r.set(v.x,v.y,v.z);return r;}
native_scene::Matrix CPUMatrix(const Fmatrix& m)
{native_scene::Matrix r;static_assert(sizeof(r)==sizeof(m),"source Fmatrix size");std::memcpy(&r,&m,sizeof(r));return r;}
Fmatrix EngineMatrix(const native_scene::Matrix& m){Fmatrix r;std::memcpy(&r,&m,sizeof(r));return r;}
}

struct NativeSceneEngineHost::Impl
{
    typedef Fmatrix Matrix;typedef CFrustum Frustum;
    typedef ISpatial* Spatial;typedef IRenderable* Object;
    typedef native_scene_visibility::Sector* Sector;
    struct VisualSlot
    {
        IRender_Visual* visual;
        xr_vector<native_scene::VisualId> children;
        xr_vector<native_scene::ParticleItem> particles;
        xr_vector<native_scene::VisualId> particle_children;
        bool level_topology_ready=false;
        u32 shadow_subtree_size=1;
        float level_lod_factor=0.f;
        explicit VisualSlot(IRender_Visual* v):visual(v){}
    };
    IRender_interface& facade;
    native_scene_visibility::PortalScene& scene;
    native_scene_visibility::Hom& hom;
    native_scene_visibility::PortalTraversal portals;
    INativeSceneMaterials& materials;
    INativeSceneLighting& lighting;
    xr_vector<native_scene::VisualId> level_visual_ids;
    xr_vector<native_shadow_static::Node> shadow_nodes;
    xr_vector<u32> shadow_children;
    bool shadow_snapshot_valid=false;
    struct ShadowVisit {const native_shadow_static::Plan* plan;bool replayed;};
    ShadowVisit* shadow_visit=nullptr;
    xr_map<IRender_Visual*,native_scene::VisualId> ids;
    xr_vector<VisualSlot*> slots;
    u32 visual_generation=0;
    xr_vector<ISpatial*> objects;
    native_scene::GraphContext graph{};
    native_scene::CameraThresholds thresholds{};
    native_scene::ScheduleState schedule;
    native_scene::OpaqueGraph<native_scene::NormalItem> normal[2];
    native_scene::OpaqueGraph<native_scene::DynamicItem> dynamic[2];
    native_scene::SortedGraph queues[5];
    xr_vector<NativeSceneEngineHost::LodItem> lods;
    Fmatrix* transform;
    bool dynamic_traversal=false;
    xr_vector<Fbox>* recorder=nullptr;
    StaticFeedback feedback=nullptr;void* feedback_context=nullptr;
    // RImplementation is static storage: these start at zero, then retain the
    // last non-null object's source .75 ROS values across static/null draws.
    float object_hemi=0,object_sun=0;

    Impl(IRender_interface& f,native_scene_visibility::PortalScene& s,native_scene_visibility::Hom& h,
         INativeSceneMaterials& m,INativeSceneLighting& l)
        :facade(f),scene(s),hom(h),portals(h),materials(m),lighting(l),transform(&Fidentity)
    {graph.world=native_scene::IdentityMatrix();graph.normal_phase=true;graph.priority_mask[0]=graph.priority_mask[1]=true;}
    ~Impl(){for(auto* slot:slots)xr_delete(slot);}
    native_scene::VisualId ID(IRender_Visual* visual)
    {
        if(!visual)return native_scene::NoVisual;
        const auto found=ids.find(visual);if(found!=ids.end())return found->second;
        R_ASSERT(slots.size()<native_scene::NoVisual);
        const auto id=static_cast<native_scene::VisualId>(slots.size());
        slots.push_back(xr_new<VisualSlot>(visual));ids.emplace(visual,id);return id;
    }
    IRender_Visual& Get(native_scene::VisualId id) const
    {R_ASSERT(id<slots.size()&&slots[id]&&slots[id]->visual);return *slots[id]->visual;}
    void PrepareLevelNode(native_scene::VisualId id)
    {
        auto& slot=*slots[id];
        if(slot.level_topology_ready)return;
        auto& visual=*slot.visual;
        switch(visual.Type)
        {
        case native_scene::Normal: case native_scene::Progressive:
        case native_scene::TreeStatic: case native_scene::TreeProgressive:
        case native_scene::Hierarchy: case native_scene::Lod:
            break;
        default:
            return; // Skeletons and particle systems own mutable children.
        }

        const auto* owner=NativeVisualData(&visual);
        R_ASSERT(owner);
        slot.level_lod_factor=owner->Data().lod_factor;
        slot.level_topology_ready=true;
        if(visual.Type!=native_scene::Hierarchy && visual.Type!=native_scene::Lod)return;

        const auto& hierarchy=static_cast<const FHierrarhyVisual&>(visual);
        slot.children.clear();
        slot.children.reserve(hierarchy.children.size());
        for(auto* child:hierarchy.children)
        {
            const auto child_id=ID(child);
            slot.children.push_back(child_id);
            if(child){
                PrepareLevelNode(child_id);
                if(visual.Type==native_scene::Hierarchy)
                    slot.shadow_subtree_size=_min(65535u,slot.shadow_subtree_size+slots[child_id]->shadow_subtree_size);
            }
        }
    }
    void BuildShadowSnapshot()
    {
        shadow_nodes.resize(slots.size());
        for(std::size_t id=0;id<slots.size();++id){
            const auto& slot=*slots[id];
            auto& node=shadow_nodes[id];node.kind=native_shadow_static::Fallback;
            if(!slot.level_topology_ready)continue;
            const auto& visual=*slot.visual;
            node.center=visual.vis.sphere.P;node.radius=visual.vis.sphere.R;node.box=visual.vis.box;
            if(visual.Type==native_scene::Hierarchy){
                node.kind=native_shadow_static::Hierarchy;
                node.child_begin=u32(shadow_children.size());node.child_count=u32(slot.children.size());
                shadow_children.insert(shadow_children.end(),slot.children.begin(),slot.children.end());
            }
            else node.kind=visual.Type==native_scene::Lod?native_shadow_static::Lod:native_shadow_static::Leaf;
        }
        shadow_snapshot_valid=true;
    }
    void Synchronize(bool read_world=false)
    {
        graph.camera=CPUVector(Device.vCameraPosition);graph.thresholds=thresholds.visuals;
        // Static/main setup does not dereference R2's previous dynamic matrix.
        // Its owner may already be gone; only an active dynamic traversal owns
        // the source transform for the duration of this read.
        if(read_world)graph.world=CPUMatrix(*transform);
    }
    native_scene::VisualView ReadVisual(native_scene::VisualId id)
    {
        IRender_Visual& v=Get(id);
        native_scene::VisualView r{};r.kind=v.Type;
        r.sphere={CPUVector(v.vis.sphere.P),v.vis.sphere.R};
        r.box={CPUVector(v.vis.box.min),CPUVector(v.vis.box.max)};
        r.skeleton_lod=native_scene::NoVisual;
        auto& slot=*slots[id];
        auto& children=slot.children;
        if(slot.level_topology_ready)
        {
            r.children={children.data(),children.size()};
            r.lod_factor=slot.level_lod_factor;
            return r;
        }
        const auto* owner=NativeVisualData(&v);
        auto* group=dynamic_cast<NativePS::CParticleGroup*>(&v);
        R_ASSERT2(owner||group||dynamic_cast<NativePS::CParticleEffect*>(&v),"Scene traversal requires a native visual CPU owner");
        r.lod_factor=owner?owner->Data().lod_factor:0;
        children.clear();
        if(auto* hierarchy=dynamic_cast<FHierrarhyVisual*>(&v))
            for(auto* child:hierarchy->children)children.push_back(ID(child));
        r.children={children.data(),children.size()};
        if(auto* skeleton=v.dcast_PKinematics())r.skeleton_lod=ID(skeleton->m_lod);
        if(group){
            slot.particles.clear();slot.particle_children.clear();
            size_t count=0;for(const auto& item:group->items)count+=item._children_related.size()+item._children_free.size();
            slot.particle_children.reserve(count);slot.particles.reserve(group->items.size());
            for(const auto& item:group->items){
                native_scene::ParticleItem entry{};entry.effect=ID(item._effect);
                const size_t start=slot.particle_children.size();
                for(auto* child:item._children_related)slot.particle_children.push_back(ID(child));
                for(auto* child:item._children_free)slot.particle_children.push_back(ID(child));
                const auto* begin=count?slot.particle_children.data()+start:nullptr;
                entry.related={begin,item._children_related.size()};
                entry.free={count?begin+item._children_related.size():nullptr,item._children_free.size()};
                slot.particles.push_back(entry);
            }
            r.particles={slot.particles.data(),slot.particles.size()};
        }
        return r;
    }
    native_scene::Visibility TestSphere(native_scene::VisualId,const native_scene::Vec3& center,float radius,u32& planes)
    {Fvector c=EngineVector(center);R_ASSERT(facade.View);return static_cast<native_scene::Visibility>(facade.View->testSphere(c,radius,planes));}
    native_scene::Visibility TestSAABB(native_scene::VisualId id,u32& planes)
    {auto& v=Get(id).vis;R_ASSERT(facade.View);return static_cast<native_scene::Visibility>(facade.View->testSAABB(v.sphere.P,v.sphere.R,v.box.data(),planes));}
    bool VisibleHOM(native_scene::VisualId id){return hom.visible(Get(id).vis)!=FALSE;}
    void CalculateBones(native_scene::VisualId id,bool force)
    {auto* s=Get(id).dcast_PKinematics();R_ASSERT(s);s->CalculateBones(force?TRUE:FALSE);Synchronize(dynamic_traversal);}
    void CalculateWallmarks(native_scene::VisualId id)
    {auto* s=Get(id).dcast_PKinematics();R_ASSERT(s);s->CalculateWallmarks();Synchronize(dynamic_traversal);}
    void InsertStatic(native_scene::VisualId id){native_scene::GraphInsertion<Impl>(*this,graph).InsertStatic(id);}
    void InsertDynamic(native_scene::VisualId id,const native_scene::Vec3& center)
    {native_scene::GraphInsertion<Impl>(*this,graph).InsertDynamic(id,center);}
    void InsertLOD(native_scene::VisualId id,float distance,float ssa){lods.push_back({id,distance,ssa});}
    u32& Marker(native_scene::VisualId id){return Get(id).vis.marker;}
    native_scene::Sphere ReadSphere(native_scene::VisualId id)
    {const auto& v=Get(id).vis.sphere;return {CPUVector(v.P),v.R};}
    const native_scene::Element* GetElement(native_scene::VisualId id,u32 slot){return materials.Lookup(Get(id),slot);}
    void Append(native_scene::Queue queue,const native_scene::GraphItem& item){queues[queue].Insert(item);}
    void AppendOpaque(bool matrix,u32 priority,const native_scene::GroupIdentity& key,const native_scene::GraphItem& item)
    {
        R_ASSERT(priority<2);
        if(matrix)dynamic[priority].Insert(key,{item.ssa,item.object,item.visual,item.world});
        else normal[priority].Insert(key,{item.ssa,item.visual});
    }
    void FeedbackStatic(native_scene::VisualId id){R_ASSERT(feedback);feedback(feedback_context,id);}
    void RecordBounds(bool matrix,const native_scene::GraphItem& item)
    {
        R_ASSERT(recorder);const Fbox& box=Get(item.visual).vis.box;
        if(matrix){Fbox transformed;const Fmatrix world=EngineMatrix(item.world);transformed.xform(box,world);recorder->push_back(transformed);}
        else recorder->push_back(box);
    }
    void AddVisual(IRender_Visual* v)
    {
        if(!v)return;
        const bool previous=dynamic_traversal;dynamic_traversal=true;Synchronize(true);
        native_scene::Traversal<Impl>(*this,graph.camera,graph.world,graph.thresholds).AddLeavesDynamic(ID(v));
        dynamic_traversal=previous;
    }
    void AddGeometry(native_scene::VisualId id)
    {
        const bool previous=dynamic_traversal;dynamic_traversal=false;Synchronize();R_ASSERT(facade.View);
        native_scene::Traversal<Impl> traversal(*this,graph.camera,graph.world,graph.thresholds);
        const bool starting_view=shadow_visit && !shadow_visit->replayed && shadow_snapshot_valid && !hom.Enabled() &&
            portals.i_start && !portals.i_start->r_frustums.empty() && facade.View==&portals.i_start->r_frustums.front();
        if(starting_view && native_shadow_static::Matches(*shadow_visit->plan,*facade.View,id)){
            shadow_visit->replayed=true;
            native_shadow_static::Replay(*shadow_visit->plan,traversal,*this);
        }else traversal.AddStatic(id,facade.View->getMask());
        dynamic_traversal=previous;
    }

    void AdvanceMarker(){++graph.marker;}
    bool HasLastSector() const{return scene.pLastSector!=nullptr;}
    native_scene::Vec3 Camera() const{return CPUVector(Device.vCameraPosition);}
    native_scene::Vec3 SpatialCenter(ISpatial* s)const{return CPUVector(s->spatial.sphere.P);}
    xr_vector<ISpatial*>& QueryMainSpatial()
    {g_SpatialSpace->q_frustum(objects,ISpatial_DB::O_ORDERED,STYPE_RENDERABLE+STYPE_LIGHTSOURCE,facade.ViewBase);return objects;}
    xr_vector<ISpatial*>& QuerySubspaceSpatial()
    {g_SpatialSpace->q_frustum(objects,ISpatial_DB::O_ORDERED,STYPE_RENDERABLE,facade.ViewBase);return objects;}
    void SetObject(IRenderable* object){graph.object=reinterpret_cast<native_scene::ObjectId>(object);}
    void UpdateViewEntityROS()
    {CObject* object=g_pGameLevel->CurrentViewEntity();if(object){auto* ros=object->ROS();if(ros)lighting.UpdateROS(*ros,*object);}}
    void UpdateSpatialROS(ISpatial* s)
    {auto* object=s->dcast_Renderable();if(object){auto* ros=object->renderable_ROS();if(ros)lighting.UpdateROS(*ros,*object);}}
    void MainPortalTraversal(const Fmatrix& vp)
    {Fmatrix m=vp;portals.thresholds=thresholds.visuals;portals.traverse(scene.pLastSector,facade.ViewBase,Device.vCameraPosition,m,
        native_scene_visibility::PortalTraversal::VQ_HOM+native_scene_visibility::PortalTraversal::VQ_SSA+native_scene_visibility::PortalTraversal::VQ_FADE);}
    const xr_vector<native_scene_visibility::Sector*>& VisibleSectors()const{return portals.r_sectors;}
    native_scene::VisualId GeometryRoot(Sector sector)const
    {R_ASSERT(sector->visual<level_visual_ids.size());return level_visual_ids[sector->visual];}
    std::size_t FrustumCount(Sector sector)const{return sector->r_frustums.size();}
    void SetFrustum(Sector sector,std::size_t n){facade.set_Frustum(&sector->r_frustums[n]);}
    void UpdateSector(ISpatial* s){s->spatial_updatesector();}
    Sector CachedSector(ISpatial* s)const
    {auto* result=dynamic_cast<Sector>(s->spatial.sector);R_ASSERT2(!s->spatial.sector||result,"Non-native sector in native spatial graph");return result;}
    bool HasSector(Sector s)const{return s!=nullptr;}
    bool IsLight(ISpatial* s)const{return (s->spatial.type&STYPE_LIGHTSOURCE)!=0;}
    IRender_Light& Light(ISpatial* s)const{auto* l=s->dcast_Light();R_ASSERT(l);return *l;}
    float LightLOD(ISpatial* s){return lighting.LightLOD(Light(s));}
    bool LightHomVisible(ISpatial* s){return hom.visible(lighting.LightHOM(Light(s)))!=FALSE;}
    void AddLight(ISpatial* s){lighting.AddLight(Light(s));}
    bool SectorTouched(Sector s)const{return portals.i_marker==s->r_marker;}
    bool SphereVisible(Sector s,std::size_t n,ISpatial* o)
    {return s->r_frustums[n].testSphere_dirty(o->spatial.sphere.P,o->spatial.sphere.R)!=FALSE;}
    bool IsRenderable(ISpatial* s)const{return (s->spatial.type&STYPE_RENDERABLE)!=0;}
    IRenderable* AsRenderable(ISpatial* s)const{return s->dcast_Renderable();}
    bool ObjectHomVisible(IRenderable* object)
    {
        R_ASSERT(object);vis_data& original=object->renderable.visual->vis;vis_data copy=original;
        copy.box.xform(object->renderable.xform);BOOL visible=hom.visible(copy);
        original.marker=copy.marker;original.accept_frame=copy.accept_frame;
        original.hom_frame=copy.hom_frame;original.hom_tested=copy.hom_tested;return visible!=FALSE;
    }
    void RenderObject(IRenderable* object){object->renderable_Render();}
    bool HasHUD()const{return g_pGameLevel!=nullptr;}
    void RenderHUD(){g_pGameLevel->pHUD->Render_Last();}
    CFrustum SaveViewBase()const{return facade.ViewBase;}
    void InstallViewBase(const CFrustum& f){facade.ViewBase=f;}
    bool HasPortalModel()const{return scene.rmPortals!=nullptr;}
    void PrecisePortals(const native_scene::Vec3& p){scene.PrecisePortals(EngineVector(p));}
    void SubspacePortalTraversal(Sector s,const Fmatrix& vp,const native_scene::Vec3& p)
    {Fmatrix m=vp;Fvector c=EngineVector(p);portals.thresholds=thresholds.visuals;portals.traverse(s,facade.ViewBase,c,m,0);}
    void RestoreViewBaseAndClearView(const CFrustum& f){facade.ViewBase=f;facade.View=nullptr;}

    struct Sink
    {
        Impl& host;
        native_scene::Span<native_scene::TextureRank> TextureList(std::uint64_t id){return host.materials.Textures(id);}
        void VertexShader(std::uint64_t id){host.materials.Bind(INativeSceneMaterials::VertexProgram,id);}
        void PixelShader(std::uint64_t id){host.materials.Bind(INativeSceneMaterials::PixelProgram,id);}
        void Constants(std::uint64_t id){host.materials.Bind(INativeSceneMaterials::ConstantTable,id);}
        void State(std::uint64_t id){host.materials.Bind(INativeSceneMaterials::StateBlock,id);}
        void Textures(std::uint64_t id){host.materials.Bind(INativeSceneMaterials::TextureList,id);}
        void Element(native_scene::ElementId id){host.materials.Bind(INativeSceneMaterials::SelectedElement,id);}
        void World(const native_scene::Matrix& m){host.materials.World(EngineMatrix(m));}
        void Object(native_scene::ObjectId id)
        {
            auto* object=reinterpret_cast<IRenderable*>(id);host.materials.ObjectWetness(object);if(!object)return;
            if(!object->renderable_ROS())return;auto& ros=*object->renderable_ROS();
            host.lighting.SmoothROS(ros,*object);
            host.object_hemi=.75f*host.lighting.Hemi(ros);host.object_sun=.75f*host.lighting.Sun(ros);
        }
        void ApplyLightMaterial(){host.materials.LightMaterial(host.object_hemi,host.object_sun);}
        void Draw(native_scene::VisualId id,float lod){host.Get(id).Render(lod);}
    };
};

NativeSceneEngineHost::NativeSceneEngineHost(IRender_interface& f,native_scene_visibility::PortalScene& s,
    native_scene_visibility::Hom& h,INativeSceneMaterials& m,INativeSceneLighting& l):impl_(new Impl(f,s,h,m,l)){}
NativeSceneEngineHost::~NativeSceneEngineHost(){xr_delete(impl_);}
void NativeSceneEngineHost::BuildLevelTree(const xr_vector<IRender_Visual*>& visuals)
{
    R_ASSERT(impl_->level_visual_ids.empty());
    impl_->level_visual_ids.reserve(visuals.size());
    for(auto* visual:visuals)
    {
        R_ASSERT(visual);
        const auto id=impl_->ID(visual);
        impl_->level_visual_ids.push_back(id);
        impl_->PrepareLevelNode(id);
    }
    impl_->BuildShadowSnapshot();
}
void NativeSceneEngineHost::ForgetVisual(IRender_Visual* v)
{
    const auto it=impl_->ids.find(v);if(it==impl_->ids.end())return;
    if(it->second<impl_->shadow_nodes.size() && impl_->slots[it->second]->level_topology_ready)
        impl_->shadow_snapshot_valid=false;
    impl_->slots[it->second]->visual=nullptr;impl_->ids.erase(it);
}
IRender_Visual* NativeSceneEngineHost::Visual(native_scene::VisualId id)const{return &impl_->Get(id);}
IRender_Visual* NativeSceneEngineHost::FindVisual(native_scene::VisualId id)const
{return id<impl_->slots.size()?impl_->slots[id]->visual:nullptr;}
u32 NativeSceneEngineHost::VisualGeneration()const{return impl_->visual_generation;}
void NativeSceneEngineHost::ClearGraphs()
{
    for(u32 i=0;i<2;++i){impl_->normal[i]=native_scene::OpaqueGraph<native_scene::NormalItem>();impl_->dynamic[i]=native_scene::OpaqueGraph<native_scene::DynamicItem>();}
    for(auto& q:impl_->queues)q=native_scene::SortedGraph();impl_->lods.clear();
    // All queues are now empty. This is the explicit level teardown boundary,
    // so no retained graph can refer to the old IDs or borrowed child ranges.
    impl_->shadow_snapshot_valid=false;impl_->shadow_visit=nullptr;
    impl_->shadow_nodes.clear();impl_->shadow_children.clear();
    impl_->level_visual_ids.clear();
    impl_->ids.clear();
    for(auto* slot:impl_->slots)xr_delete(slot);
    impl_->slots.clear();
    ++impl_->visual_generation;
    impl_->transform=&Fidentity;impl_->graph.world=native_scene::IdentityMatrix();impl_->graph.object=0;
}
void NativeSceneEngineHost::Calculate(const native_scene::CameraSettings& settings)
{
    impl_->thresholds=native_scene::CalculateThresholds(settings);impl_->Synchronize();
    impl_->scene.CalculateCamera(Device.vCameraPosition);impl_->lighting.UpdateLights();
    impl_->objects.clear();g_SpatialSpace->q_sphere(impl_->objects,0,STYPE_LIGHTSOURCE,Device.vCameraPosition,EPS_L);
    for(auto* spatial:impl_->objects)
    {
        spatial->spatial_updatesector();if(!spatial->spatial.sector)continue;
        VERIFY(spatial->spatial.type&STYPE_LIGHTSOURCE);impl_->lighting.AddLight(impl_->Light(spatial));
    }
}
void NativeSceneEngineHost::ConfigurePhase(bool n,bool p0,bool p1,bool w)
{impl_->graph.normal_phase=n;impl_->graph.priority_mask[0]=p0;impl_->graph.priority_mask[1]=p1;impl_->graph.capture_wallmarks=w;}
void NativeSceneEngineHost::SetDistortion(bool b){impl_->graph.distortion=b;}
void NativeSceneEngineHost::SetTransform(Fmatrix* p){R_ASSERT(p);impl_->transform=p;}
void NativeSceneEngineHost::SetObject(IRenderable* p){impl_->SetObject(p);}
void NativeSceneEngineHost::SetHUD(bool b){impl_->graph.hud=b;}
bool NativeSceneEngineHost::GetHUD()const{return impl_->graph.hud;}
void NativeSceneEngineHost::SetInvisible(bool b){impl_->graph.invisible=b;}
void NativeSceneEngineHost::SetRecorder(xr_vector<Fbox>* p){impl_->recorder=p;impl_->graph.record_bounds=p!=nullptr;}
void NativeSceneEngineHost::SetFeedback(StaticFeedback f,void* c,u32 b)
{impl_->feedback=f;impl_->feedback_context=c;impl_->graph.feedback=f!=nullptr;impl_->graph.feedback_breakpoint=b;}
void NativeSceneEngineHost::ResetStaticCounter(){impl_->graph.static_counter=0;}
u32 NativeSceneEngineHost::StaticCounter()const{return impl_->graph.static_counter;}
u32 NativeSceneEngineHost::CurrentMarker()const{return impl_->graph.marker;}
void NativeSceneEngineHost::AdvanceMarker(){impl_->AdvanceMarker();}
void NativeSceneEngineHost::InsertStatic(IRender_Visual* v){R_ASSERT(v);impl_->Synchronize();impl_->InsertStatic(impl_->ID(v));}
bool NativeSceneEngineHost::HasOpaque(u32 priority)const
{R_ASSERT(priority<2);return !impl_->normal[priority].Empty()||!impl_->dynamic[priority].Empty();}
void NativeSceneEngineHost::AddVisual(IRender_Visual* v){impl_->AddVisual(v);}
void NativeSceneEngineHost::AddGeometry(IRender_Visual* v){impl_->AddGeometry(impl_->ID(v));}
void NativeSceneEngineHost::Main(const Fmatrix& m,bool fportals)
{
    // Source render_main ignores _fportals; PHASE_NORMAL is independent.
    (void)fportals;impl_->Synchronize();
    native_scene::Schedule<Impl>(*impl_,impl_->schedule).Main(m,impl_->graph.normal_phase);
}
bool NativeSceneEngineHost::ShadowStaticInput(IRender_Sector* s,native_shadow_static::Input& input) const
{
    if(!impl_->shadow_snapshot_valid)return false;
    auto* sector=dynamic_cast<native_scene_visibility::Sector*>(s);
    if(!sector||sector->visual>=impl_->level_visual_ids.size())return false;
    const auto root=impl_->GeometryRoot(sector);
    if(root>=impl_->shadow_nodes.size()||impl_->shadow_nodes[root].kind!=native_shadow_static::Hierarchy)return false;
    input={impl_->shadow_nodes.data(),impl_->shadow_nodes.size(),impl_->shadow_children.data(),
        impl_->shadow_children.size(),root,impl_->slots[root]->shadow_subtree_size};
    return true;
}
bool NativeSceneEngineHost::Subspace(IRender_Sector* s,const CFrustum& f,const Fmatrix& m,const Fvector& p,
    bool d,bool precise,const native_shadow_static::Plan* prepared)
{
    auto* sector=dynamic_cast<native_scene_visibility::Sector*>(s);R_ASSERT(sector);impl_->Synchronize();
    struct RestoreVisit {
        Impl& host;Impl::ShadowVisit* previous;
        ~RestoreVisit(){host.shadow_visit=previous;}
    } restore{*impl_,impl_->shadow_visit};
    Impl::ShadowVisit visit={prepared,false};
    impl_->shadow_visit=prepared?&visit:nullptr;
    native_scene::Schedule<Impl>(*impl_,impl_->schedule).Subspace(sector,f,m,CPUVector(p),d,precise);
    return visit.replayed;
}
void NativeSceneEngineHost::RenderGraph(u32 priority,bool clear)
{
    R_ASSERT(priority<2);Impl::Sink sink{*impl_};Device.Statistic->RenderDUMP.Begin();
    impl_->materials.ObjectWetness(nullptr);
    impl_->normal[priority].Render(sink,impl_->thresholds.hzb_vs_textures,impl_->thresholds.visuals,clear);
    impl_->dynamic[priority].Render(sink,impl_->thresholds.hzb_vs_textures,impl_->thresholds.visuals,clear);
    impl_->materials.ObjectWetness(nullptr);
    Device.Statistic->RenderDUMP.End();
}
void NativeSceneEngineHost::RenderHUD()
{
    ENGINE_API extern float psHUD_FOV;
    Fmatrix old=Device.mProject,full=Device.mFullTransform;
    Device.mProject.build_projection(deg2rad(psHUD_FOV*Device.fFOV),Device.fASPECT,VIEWPORT_NEAR,
        g_pGamePersistent->Environment().CurrentEnv.far_plane);
    Device.mFullTransform.mul(Device.mProject,Device.mView);impl_->materials.Projection(Device.mProject);
    impl_->materials.DepthRange(0,.02f);Impl::Sink sink{*impl_};
    impl_->queues[native_scene::Hud].Render(false,sink,impl_->thresholds.visuals);
    impl_->materials.ObjectWetness(nullptr);
    impl_->materials.DepthRange(0,1);Device.mProject=old;Device.mFullTransform=full;impl_->materials.Projection(Device.mProject);
}
void NativeSceneEngineHost::RenderQueue(native_scene::Queue q)
{
    if(q==native_scene::Hud){RenderHUD();return;}Impl::Sink sink{*impl_};
    impl_->queues[q].Render(q==native_scene::Sorted||q==native_scene::Distortion,sink,impl_->thresholds.visuals);
    impl_->materials.ObjectWetness(nullptr);
}
std::size_t NativeSceneEngineHost::QueueSize(native_scene::Queue q)const{return impl_->queues[q].Size();}
const xr_vector<NativeSceneEngineHost::LodItem>& NativeSceneEngineHost::Lods()const{return impl_->lods;}
void NativeSceneEngineHost::ClearLods(){impl_->lods.clear();}
const native_scene::CameraThresholds& NativeSceneEngineHost::Thresholds()const{return impl_->thresholds;}
native_scene_visibility::PortalTraversal& NativeSceneEngineHost::Portals(){return impl_->portals;}
