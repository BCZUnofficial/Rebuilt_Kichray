// Standalone math precedes the legacy engine CRT deprecation pragmas.
#include "NativeSunShaftsMath.h"
#include "NativeRainMath.h"
#include "NativeWaterFootprint.h"
#include "NativeWaterShoreMap.h"
#include "NativeWaterRippleTransport.h"
#include "stdafx.h"
#include "NativeWorldLightPasses.h"
#include "NativeLightGpuMetrics.h"
#include "NativeWaterDirectMapDX11.h"
#include "NativeWorldSunShaftsDX11.h"
#include "NativeWorldRainDX11.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
#include "NativeWorldScene.h"
#include "NativeWorldQueriesDX11.h"
#include "NativeSceneLightVisibility.h"
#include "NativeShadowVisibility.h"
#include "NativeSpotPlan.h"
#include "NativeShadowAtlas.h"
#include "NativeLocalLightSchedule.h"
#include "NativeShadowStaticPlan.h"
#include "../xrCore/xrCpuTasks.h"
#include "NativeLightingFrame.h"
#include "NativeLightingPackets.h"
#include "NativeLightingIndirect.h"
#include "NativeSunPass.h"
#include "NativeRenderResourcesDX11.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "Environment.h"
#include "xrRender/xrRender_console.h"
#include <array>
#include <map>
#include <tuple>
#include <cstring>
#include <cstddef>
extern float ps_r2_gloss_factor;

namespace {
native_scene::Matrix Matrix(const Fmatrix& m){native_scene::Matrix r;static_assert(sizeof(r)==sizeof(m),"matrix storage");std::memcpy(&r,&m,sizeof(r));return r;}
Fmatrix Matrix(const native_scene::Matrix& m){Fmatrix r;std::memcpy(&r,&m,sizeof(r));return r;}
native_scene::Vec3 Vector(const Fvector& v){return {v.x,v.y,v.z};}
Fvector Vector(const native_scene::Vec3& v){Fvector r;r.set(v.x,v.y,v.z);return r;}
native_scene::Box Box(const Fbox& b){return {Vector(b.min),Vector(b.max)};}
CFrustum Frustum(const native_sun::Plan& p){CFrustum f;f._clear();for(const auto& n:p.planes){Fplane plane;plane.n=Vector(n.normal);plane.d=n.distance;f._add(plane);}return f;}
int RandomInt(void*,int minimum,int maximum){return Random.randI(minimum,maximum);}
void CollectWater(const native_model::VisualData& data, NativeWorldMaterialSet& materials,
                  std::vector<native_rain::WaterTriangle>& triangles)
{
    if (data.has_mesh) {
        const auto* element = materials.Lookup(data,0);
        const auto* record = element ? materials.ElementRecordById(element->id) : nullptr;
        if (record && record->recipe) {
            for (const auto* materialPass : record->passes) {
                const auto& pass = materialPass->recipe->passes[materialPass->pass];
                if (pass.vertex_shader == "water" && pass.pixel_shader == "water") {
                    // Unknown or opaque covers still mask rain puddles and stop
                    // caustics from a second water surface higher in the column.
                    float transmission=0.f;
                    if (materialPass->water_profile == native_water::Profile::Clear) transmission = 1.f;
                    if (materialPass->water_profile == native_water::Profile::Studen) transmission = .38f;
                    bool usesWaterNormal=false;
                    for(const auto& sampler:pass.samplers){
                        if(sampler.name=="s_nmap" && sampler.texture=="water\\water_normal")usesWaterNormal=true;
                    }
                    native_rain::AppendWaterMesh(data,triangles,transmission,usesWaterNormal);
                    break;
                }
            }
        }
    }
    // Linked children already have their own entry in the level visual table.
    for (const auto& child : data.children) CollectWater(child,materials,triangles);
}
// The terrain basin separates submerged props and the exposed lake bed from
// dry geometry under the lake (e.g. a tunnel). Bridges/pipes are not the bed.
void CollectBasin(const native_model::VisualData& data,NativeWorldMaterialSet& materials,
                  const Fbox& water,std::vector<native_rain::WaterTriangle>& bed)
{
    const auto& b=data.bounds;
    if(data.has_mesh && b.minimum.x<=water.max.x && b.maximum.x>=water.min.x &&
       b.minimum.z<=water.max.z && b.maximum.z>=water.min.z && b.minimum.y<=water.max.y+.025f) {
        const auto* element=materials.Lookup(data,0);
        const auto* record=element?materials.ElementRecordById(element->id):nullptr;
        if(record)for(const auto* binding:record->passes) {
            const auto& ps=binding->recipe->passes[binding->pass].pixel_shader;
            if(ps.compare(0,12,"deffer_impl_")==0) {
                native_rain::AppendWaterMesh(data,bed,0.f,false);
                break;
            }
        }
    }
    for(const auto& child:data.children)CollectBasin(child,materials,water,bed);
}
float SunShadowCoverageFov()
{
    // The weapon lens narrows the frame. Keep the shadow texels at their
    // ordinary world size through zoom, and still cover genuinely wider views.
    float normal_fov = 67.5f;
#ifdef DEBUG
    float minimum = 0, maximum = 0;
    if (Console)
        Console->GetFloat("fov", normal_fov, minimum, maximum);
#endif
    return _max(Device.fFOV, normal_fov);
}

// Render-thread diagnostics. Times are wall-clock microseconds summed over
// gameplay frames. Maxima are per call. Ready-on-first-read is not a stall.
struct LightCpuMetrics
{
    struct Span
    {
        u64 ticks=0,largest=0;
        u32 calls=0,stalls=0,timeouts=0;
        void Add(u64 elapsed)
        {
            ticks+=elapsed;
            if(largest<elapsed)largest=elapsed;
            ++calls;
        }
    };
    const bool enabled=strstr(Core.Params,"-r4_light_metrics")!=nullptr;
    bool recording=false;
    u32 frames=0;
    u32 deferred=0,late_negative=0,pressure=0,discarded=0,peak_pending=0;
    Span event,light,caster,collect,submit;
    Span local_render,static_work,static_join;
    u32 static_submitted=0,static_workers=0,static_used=0,static_nodes=0,static_actions=0;
    u64 static_owner_ticks=0;

    static u64 Tick()
    {
        LARGE_INTEGER value;
        QueryPerformanceCounter(&value);
        return u64(value.QuadPart);
    }
    static double Microseconds(u64 value){return double(value)*1000000.0/double(CPU::qpc_freq);}

    template<class Operation>
    void MeasureQuery(Span& span,NativeWorldQueriesDX11& queries,Operation operation)
    {
        if(!recording){operation();return;}
        const auto before=queries.ReadStatistics();
        const u64 start=Tick();
        operation();
        const u64 elapsed=Tick()-start;
        const auto after=queries.ReadStatistics();
        const u64 polls=after.polls-before.polls;
        const u32 timeouts=u32(after.timeouts-before.timeouts);
        // Frame events count pending polls. Occlusion queries also count their
        // terminal read, except when a timeout exits on a pending result.
        const bool frame_event=&span==&event;
        if(!frame_event && !polls)return; // Occlusion queries disabled by launch option.
        span.Add(elapsed);
        if(frame_event ? polls>0 : (polls>1 || timeouts!=0))++span.stalls;
        span.timeouts+=timeouts;
    }

    void EndFrame()
    {
        recording=false;
        if(++frames==120)Flush();
    }
    void Flush()
    {
        if(!frames)return;
        Msg("* [r4_light_metrics] frame=%u frames=%u event_calls=%u event_stalled=%u event_timeout=%u event_us=%.1f event_max_us=%.1f "
            "light_reads=%u light_stalled=%u light_timeout=%u light_us=%.1f light_max_us=%.1f "
            "caster_reads=%u caster_stalled=%u caster_timeout=%u caster_us=%.1f caster_max_us=%.1f "
            "shadow_collects=%u shadow_collect_us=%.1f shadow_collect_max_us=%.1f "
            "light_deferred=%u light_late_negative=%u light_pressure=%u light_discard=%u light_peak_pending=%u "
            "light_submit_calls=%u light_submit_us=%.1f light_submit_max_us=%.1f",
            Device.dwFrame,frames,event.calls,event.stalls,event.timeouts,Microseconds(event.ticks),Microseconds(event.largest),
            light.calls,light.stalls,light.timeouts,Microseconds(light.ticks),Microseconds(light.largest),
            caster.calls,caster.stalls,caster.timeouts,Microseconds(caster.ticks),Microseconds(caster.largest),
            collect.calls,Microseconds(collect.ticks),Microseconds(collect.largest),
            deferred,late_negative,pressure,discarded,peak_pending,
            submit.calls,Microseconds(submit.ticks),Microseconds(submit.largest));
        Msg("* [r4_shadow_workers] frame=%u frames=%u local_calls=%u local_us=%.1f local_max_us=%.1f "
            "submitted=%u worker=%u caller=%u used=%u nodes=%u actions=%u build_us=%.1f "
            "caller_build_us=%.1f wait_us=%.1f wait_max_us=%.1f",
            Device.dwFrame,frames,local_render.calls,Microseconds(local_render.ticks),Microseconds(local_render.largest),
            static_submitted,static_workers,static_work.calls-static_workers,static_used,static_nodes,static_actions,
            Microseconds(static_work.ticks),Microseconds(static_owner_ticks),
            Microseconds(static_join.ticks),Microseconds(static_join.largest));
        local_render={};static_work={};static_join={};
        static_submitted=static_workers=static_used=static_nodes=static_actions=0;
        static_owner_ticks=0;
        frames=deferred=late_negative=pressure=discarded=peak_pending=0;
        event={};light={};caster={};collect={};submit={};
    }
};
// The worker sees only level-owned immutable topology, copied view inputs and
// its own output. Light identities, scene callbacks and metrics stay on the owner.
struct ShadowStaticJobs
{
    struct Work
    {
        native_shadow_static::Input input;
        CFrustum frustum;
        native_shadow_static::Plan plan;
        DWORD owner_thread=0;
        u64 ticks=0;
        bool ran_on_worker=false;
        static void __cdecl Run(void* context)
        {
            auto& work=*static_cast<Work*>(context);
            const u64 start=work.owner_thread?LightCpuMetrics::Tick():0;
            native_shadow_static::Build(work.input,work.frustum,work.plan);
            if(work.owner_thread){
                work.ticks=LightCpuMetrics::Tick()-start;
                work.ran_on_worker=GetCurrentThreadId()!=work.owner_thread;
            }
        }
    };
    struct Entry
    {
        xr_cpu_tasks::Task ticket;
        Work work;
        NativeSceneLight* light=nullptr;
        IRender_Sector* sector=nullptr;
        Fmatrix combined;
    };
    static constexpr unsigned Capacity=4;
    static constexpr unsigned MinSubtree=256;
    Entry entries[Capacity];
    unsigned count=0;
    const bool enabled=strstr(Core.Params,"-r4_shadow_static_serial")==nullptr;

    void Cancel(NativeSceneLight* retiring=nullptr)
    {
        for(unsigned i=0;i<count;++i){
            auto& entry=entries[i];
            if(entry.light && (!retiring || retiring==entry.light)){
                xr_cpu_tasks::Cancel(entry.ticket);
                entry.light=nullptr;
            }
        }
        if(!retiring)count=0;
    }

    template<class SpotLookup>
    void Start(const xr_vector<NativeSceneLight*>& packed,NativeSceneEngineHost& scene,
        LightCpuMetrics& metrics,SpotLookup spot)
    {
        if(!enabled || packed.size()<2 || !xr_cpu_tasks::WorkerCount())return;
        // Leave the first shadow on the owner. Its traversal, geometry and draw
        // setup give the other candidates time to finish before consumption.
        for(std::size_t n=packed.size()-1;n>0 && count<Capacity;--n){
            auto* light=packed[n-1];
            auto& entry=entries[count];
            auto& work=entry.work;
            if(!scene.ShadowStaticInput(light->spatial.sector,work.input) || work.input.subtree_size<MinSubtree)continue;
            entry.combined=spot(light).combine;
            work.frustum.CreateFromMatrix(entry.combined,FRUSTUM_P_ALL);
            work.owner_thread=metrics.recording?GetCurrentThreadId():0;
            if(!xr_cpu_tasks::Submit(entry.ticket,&Work::Run,&work))continue;
            entry.light=light;
            entry.sector=light->spatial.sector;
            ++count;
            if(metrics.recording)++metrics.static_submitted;
        }
    }

    const Work* Take(NativeSceneLight* light,const Fmatrix& combined,LightCpuMetrics& metrics)
    {
        for(unsigned i=0;i<count;++i){
            auto& entry=entries[i];
            if(entry.light!=light)continue;
            const u64 start=metrics.recording?LightCpuMetrics::Tick():0;
            xr_cpu_tasks::Wait(entry.ticket);
            entry.light=nullptr;
            const auto& work=entry.work;
            const bool valid=work.plan.complete && entry.sector==light->spatial.sector &&
                std::memcmp(&entry.combined,&combined,sizeof(combined))==0;
            if(metrics.recording){
                metrics.static_join.Add(LightCpuMetrics::Tick()-start);
                metrics.static_work.Add(work.ticks);
                if(work.ran_on_worker)++metrics.static_workers;
                else metrics.static_owner_ticks+=work.ticks;
                metrics.static_nodes+=work.plan.visited;
            }
            return valid?&work:nullptr;
        }
        return nullptr;
    }
};
void Copy(NativeWorldLightingConstantsDX11& target,const native_lighting::Constants& source)
{
    static_assert(sizeof(target)==sizeof(source),"lighting constants ABI");
    static_assert(offsetof(NativeWorldLightingConstantsDX11,material)==offsetof(native_lighting::Constants,material),"lighting constants offsets");
    std::memcpy(&target,&source,sizeof(target));
}
}
struct NativeWorldLightPasses::Impl:INativeLightLifecycle,INativeLightQueryBridge,INativeReflectedLightConsumer
{
    NativeWorldScene& scene;NativeRenderResourcesDX11& core;NativeWorldLightingDX11 gpu;
    NativeDeviceDX11& device;
    NativeLightGpuMetrics gpu_metrics;
    NativeWorldSunShaftsDX11 shafts;
    NativeWorldRainDX11 rain;
    NativeWaterDirectMapDX11 water_direct;
    native_sun::Plan water_direct_plan;
    bool writing_water_direct=false;
    u32 water_direct_frame=0xffffffffu;
    NativeTextureDX11* rain_splash=nullptr,*rain_flowing=nullptr;
    NativeTextureDX11* caustic_vertical=nullptr;
    NativeTextureDX11* caustic_horizontal=nullptr;
    NativeTextureDX11* caustic_water_normal=nullptr;
    native_water::TransportClock caustic_clock;
    struct WaterPatch { Fbox bounds; float height; float area; };
    xr_vector<WaterPatch> planar_patches;
    bool rain_bounds_ready=false;
    float rain_min_y=0,rain_max_y=0;
    u32 rain_sector=0;
    NativeWorldQueriesDX11 queries;NativeShadowVisibility visibility;
    NativeLightQueryOwners query_owners;
    NativeWorldLightingProfileDX11 profile;bool dbt=false,created=false;
    INativeWorldLightConsumers* consumers=nullptr;
    NativeSceneLightPackage normal,pending;NativeShadowAtlas atlas;
    std::map<NativeSceneLight*,NativeSpotPlan> spots;
    xr_vector<Fbox> receivers,casters;
    NativeWorldGeometryDX11::SunContactRegion sun_contact_region={};
    native_sun::Input sun_input{};native_sun::Plan sun_plan;
    native_sun::SurfaceSplit surface_split{},middle_split{};
    std::array<native_sun::SurfaceGrid,3> surface_grids{};
    native_sun::SurfaceGrid contact_grid{};
    Fmatrix history_view_projection{};
    Fvector history_sun{};
    u32 history_frame=0xffffffffu;
    NativeWorldSunDrawDX11::History sun_history{};
    bool middle_requested=false;
    native_lighting::SunState sun_state;
    NativeTextureDX11* cloud_mask=nullptr;
    NativeTextureDX11* default_spot=nullptr;
    struct Projectors{shared_str names[2];NativeTextureDX11* textures[2]={};};
    std::map<NativeSceneLight*,Projectors> projectors;
    u32 accumulator_frame=0xffffffffu,marker=5;
    Statistics stats;
    LightCpuMetrics cpu_metrics;
    ShadowStaticJobs static_jobs;
    Impl(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& c)
        :scene(s),core(c),gpu(d,c,s.DrawContext().GPU(),s.DrawContext().VertexStream()),
         device(d),gpu_metrics(d,strstr(Core.Params,"-r4_light_metrics")!=nullptr),shafts(d),rain(d),
         queries(d,strstr(Core.Params,"-no_occq")==nullptr),visibility(s.Host(),*this){}
    void Check(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),gpu.LastDiagnostic());}
    void QueryCheck(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),queries.LastDiagnostic());}
    void EndShadow(){if(scene.DrawContext().Active())scene.DrawContext().EndShadow();}
    void Retiring(NativeSceneLight& light)override
    {
        static_jobs.Cancel(&light);
        NativeLightVisibilityDiscard(light,*this);
        visibility.Flush(light);spots.erase(&light);auto i=projectors.find(&light);
        if(i!=projectors.end()){for(auto*& texture:i->second.textures)core.ReleaseTexture(texture);projectors.erase(i);}
    }
    void TextureChanged(NativeSceneLight& light)override
    {
        auto& p=projectors[&light];const shared_str names[]={light.point_texture,light.spot_texture};
        for(u32 i=0;i<2;++i)if(p.names[i]!=names[i]){core.ReleaseTexture(p.textures[i]);p.names[i]=names[i];if(names[i].size())p.textures[i]=core.AcquireTexture(names[i].c_str());}
    }
    void World(const Fmatrix& m)override{scene.World(m);}
    u32 Begin(u32& id)override{u32 order=0;QueryCheck(queries.Begin(id,order));return order;}
    void End(u32& id)override{QueryCheck(queries.End(id));}
    u32 ReadVisibility(u32& id,LightCpuMetrics::Span& span)
    {
        u32 count=0;
        cpu_metrics.MeasureQuery(span,queries,[&](){QueryCheck(queries.Get(id,count));});
        return count;
    }
    u32 Get(u32& id)override{return ReadVisibility(id,cpu_metrics.caster);}
    bool TryBeginLight(NativeSceneLight& light)override
    {
        query_owners.Add(light);
        const HRESULT hr=queries.TryBegin(light.vis.query_id,light.vis.query_order);
        if(hr!=S_OK){
            query_owners.Remove(light);
            QueryCheck(hr);
            if(cpu_metrics.recording)++cpu_metrics.pressure;
            return false;
        }
        if(cpu_metrics.recording)cpu_metrics.peak_pending=_max(cpu_metrics.peak_pending,query_owners.Count());
        return true;
    }
    void EndLight(u32& id)override{QueryCheck(queries.EndLocal(id));}
    bool TryReadLight(NativeSceneLight& light,u32& fragments)override
    {
        HRESULT result;
        cpu_metrics.MeasureQuery(cpu_metrics.light,queries,[&](){
            result=queries.TryGet(light.vis.query_id,fragments);
            QueryCheck(result);
        });
        if(result==S_FALSE){
            if(cpu_metrics.recording)++cpu_metrics.deferred;
            return false;
        }
        query_owners.Remove(light);
        if(cpu_metrics.recording && fragments<=4 && light.vis.query_frame!=Device.dwFrame)++cpu_metrics.late_negative;
        return true;
    }
    void DiscardLight(NativeSceneLight& light)override
    {
        QueryCheck(queries.Discard(light.vis.query_id));
        query_owners.Remove(light);
        if(cpu_metrics.recording)++cpu_metrics.discarded;
    }
    void ClearLocalVisibility()
    {
        query_owners.DiscardAll(*this);
        // Previously consumed negatives must also be invalid after a device or
        // level transition, even when the next render shares the frame number.
        for(const auto& item:projectors){
            auto& light=*item.first;
            light.InvalidateLocalVisibility();
            light.vis.last_prepare_frame=light.vis.last_poll_frame=~0u;
        }
    }
    native_lighting::PacketFrame PacketFrame(bool sun=false)const
    {
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        native_lighting::PacketFrame f={};f.view=Matrix(Device.mView);f.projection=Matrix(Device.mProject);f.full=Matrix(Device.mFullTransform);
        f.camera=Vector(Device.vCameraPosition);f.camera_direction=Vector(Device.vCameraDirection);
        f.width=Device.dwWidth;f.height=Device.dwHeight;f.shadow_size=sun?profile.sun_shadow_size:profile.shadow_size;f.gloss_factor=ps_r2_gloss_factor;
        scene.DrawContext().CopyMaterial(f.material);
        f.sun_near=ps_r2_sun_near;f.near_scale=ps_r2_sun_depth_near_scale;f.near_bias=ps_r2_sun_depth_near_bias;
        f.far_scale=ps_r2_sun_depth_far_scale;f.far_bias=ps_r2_sun_depth_far_bias;f.tsm_bias=ps_r2_sun_tsm_bias;
        f.local_scale=ps_r2_ls_depth_scale;f.local_bias=ps_r2_ls_depth_bias;f.wind_direction=env.wind_direction;f.time_delta=Device.fTimeDelta;
        f.hardware_shadow=profile.hardware_shadow;f.sun_filter=profile.sun_filter;f.depth_bounds_supported=dbt;
        f.depth_bounds_enabled=ps_r2_ls_flags.test(R2FLAG_USE_NVDBT)!=FALSE;return f;
    }
    static NativeWorldLocalDrawDX11::Volume VolumeType(const NativeSceneLight& light)
    {
        return light.flags.type==IRender_Light::POINT?NativeWorldLocalDrawDX11::Point:
            light.flags.type==IRender_Light::OMNIPART?NativeWorldLocalDrawDX11::OmniPart:NativeWorldLocalDrawDX11::Spot;
    }
    void DrawVolume(NativeSceneLight& light)override
    {
        NativeWorldLocalDrawDX11 draw;
        draw.volume=VolumeType(light);
        native_lighting::BuildVolumeMatrix(PacketFrame(),Matrix(light.m_xform),draw.constants.world_view_projection);
        Check(gpu.DrawOcclusionVolume(draw));
    }
    void LightCounts(std::size_t shadowed,std::size_t unshadowed){stats.shadowed=shadowed;stats.unshadowed=unshadowed;}
    void Prepare(NativeSceneLight* light)
    {
        TextureChanged(*light);
        NativeLightVisibilityPrepare(*light,*this);
    }
    void UpdateVisibility(NativeSceneLight* light){NativeLightVisibilityUpdate(*light,*this);}
    NativeSpotPlan& Spot(NativeSceneLight* light){return spots[light];}
    void ComputeSpot(NativeSceneLight* light){NativeComputeSpotPlan(light,Spot(light));}
    void ResetAtlas(){atlas.initialize(profile.shadow_size);}
    bool Pack(NativeSceneLight* light){auto& s=Spot(light);NativeShadowRect r;if(!atlas.push(r,s.size))return false;s.posX=r.min.x;s.posY=r.min.y;return true;}
    void HomDisable(){scene.Level().HOM().Disable();}
    void DisableHOM(){HomDisable();}
    void AtlasUsed(){++stats.atlas_used;}
    void AtlasMerged(){++stats.atlas_merged;}
    void FinalClip(){++stats.final_clip;}
    void ClearSpotDepth(){} // Source phase_smap_spot_clear has no executable statements.
    void RememberLastFrame(NativeSceneLight* light){scene.Lights().last_frame.push_back(light);}
    void ShadowPhase(){scene.ConfigurePhase(false,true,profile.translucent_shadows);}
    void ShadowPriorities(){scene.ConfigurePhase(false,true,profile.translucent_shadows);}
    void DefaultPriorities(){scene.ConfigurePhase(false,true,false);}
    void Priority(bool a,bool b){scene.ConfigurePhase(false,a,b);}
    void VisibilityBegin(NativeSceneLight* light){visibility.Begin(*light);}
    void VisibilityEnd(NativeSceneLight* light){visibility.End(*light);}
    void Subspace(NativeSceneLight* light)
    {
        const u64 start=cpu_metrics.recording?LightCpuMetrics::Tick():0;
        auto& s=Spot(light);
        const auto* prepared=static_jobs.Take(light,s.combine,cpu_metrics);
        if(prepared){
            const bool replayed=scene.Host().Subspace(light->spatial.sector,prepared->frustum,s.combine,
                light->position,true,false,&prepared->plan);
            if(cpu_metrics.recording && replayed){
                ++cpu_metrics.static_used;
                cpu_metrics.static_actions+=prepared->plan.count;
            }
        }else{
            CFrustum f;f.CreateFromMatrix(s.combine,FRUSTUM_P_ALL);
            scene.Host().Subspace(light->spatial.sector,f,s.combine,light->position,true);
        }
        if(cpu_metrics.recording)cpu_metrics.collect.Add(LightCpuMetrics::Tick()-start);
    }
    bool HasNormal(){return scene.Host().HasOpaque(0);}
    bool HasSpecial(){return scene.Host().HasOpaque(1)||scene.Host().QueueSize(native_scene::Queue::Sorted)!=0;}
    bool NormalGraphAny(){return HasNormal();}bool SpecialGraphAny(){return HasSpecial();}
    NativeWorldGeometryDX11::ShadowPass ShadowTarget(bool sun=false)
    {
        const auto target=gpu.BorrowedShadowTargets(sun);NativeWorldGeometryDX11::ShadowPass pass;
        pass.colors[0]=target.color_target;pass.depth=target.depth_target;
        pass.width=pass.height=pass.target_width=pass.target_height=target.size;
        pass.color_write_mask=profile.hardware_shadow?0:15;return pass;
    }
    void BeginSpot(NativeSceneLight* light)
    {
        EndShadow();const auto& s=Spot(light);const std::int32_t rect[]={s32(s.posX),s32(s.posY),s32(s.posX+s.size),s32(s.posY+s.size)};
        Check(gpu.ClearShadowDepth(rect));auto pass=ShadowTarget();pass.x=s.posX;pass.y=s.posY;pass.width=pass.height=s.size;
        scene.DrawContext().BeginShadow(pass,s.view,s.project);
    }
    void SpotMatrices(NativeSceneLight*){} // Published atomically by BeginShadow above.
    void BeginTranslucentSpot(NativeSceneLight* light){R_ASSERT(consumers);consumers->BeginTranslucentSpot(*light);}
    void Graph(u32 priority){if(priority==0)scene.Host().RenderGraph(0);else{R_ASSERT(consumers);consumers->SpecialCasters();}}
    void Sorted(){R_ASSERT(consumers);consumers->SortedCasters();}
    void Accumulator()
    {
        EndShadow();Check(gpu.BeginAccumulator(Device.dwFrame));
        if(accumulator_frame!=Device.dwFrame){accumulator_frame=Device.dwFrame;marker=5;
            scene.DrawContext().View(Device.mView);scene.Projection(Device.mProject);
            R_ASSERT(consumers);consumers->Emissive();scene.DrawContext().GPU().InvalidateBindings();core.InvalidateBindings();}
    }
    NativeTextureDX11* Projector(NativeSceneLight& light)
    {
        const auto name=light.flags.type==IRender_Light::OMNIPART?light.point_texture:light.spot_texture;
        if(!name.size())return light.flags.type==IRender_Light::OMNIPART?nullptr:default_spot;
        auto i=projectors.find(&light);R_ASSERT2(i!=projectors.end(),"Light projector must be prepared before submit");return i->second.textures[light.flags.type==IRender_Light::OMNIPART?0:1];
    }
    void AccumulateLocal(NativeSceneLight* light,bool point)
    {
        Accumulator();++stats.visible_lights;light->xform_calc();scene.World(light->m_xform);
        scene.DrawContext().View(Device.mView);scene.Projection(Device.mProject);
        native_lighting::LocalInput input={};input.world=Matrix(light->m_xform);input.position=Vector(light->position);
        input.direction=Vector(light->direction);input.color={light->color.r,light->color.g,light->color.b};input.range=light->range;
        input.spatial={Vector(light->spatial.sphere.P),light->spatial.sphere.R};input.lod=point?1.f:light->get_LOD();
        input.volume=point?native_lighting::LightVolume::Point:light->flags.type==IRender_Light::OMNIPART?native_lighting::LightVolume::OmniPart:native_lighting::LightVolume::Spot;
        input.shadow=light->flags.bShadow!=0;
        if(!point){const auto& s=Spot(light);input.shadow_view=Matrix(s.view);input.shadow_projection=Matrix(s.project);input.tile_size=s.size;input.tile_x=s.posX;input.tile_y=s.posY;input.translucent=s.transluent!=FALSE;}
        const auto frame=PacketFrame();input.source_sphere_fully_visible=frame.depth_bounds_supported&&frame.depth_bounds_enabled&&native_lighting::SourceDepthBoundsEligible(::Render->ViewBase,input.spatial);
        native_lighting::LocalPacket packet;native_lighting::BuildLocalPacket(frame,input,packet);
        NativeWorldLocalDrawDX11 draw;draw.volume=VolumeType(*light);
        Copy(draw.constants,packet.constants);draw.element=NativeWorldLocalDrawDX11::Element(packet.element);
        draw.marker=marker;draw.depth_bounds={packet.depth_bounds.enabled,packet.depth_bounds.minimum,packet.depth_bounds.maximum};
        draw.projector=point?nullptr:Projector(*light);draw.continual_time=Device.dwTimeContinual;Check(gpu.Local(draw));marker+=2;
    }
    void Point(NativeSceneLight* light){AccumulateLocal(light,true);}
    void SpotLight(NativeSceneLight* light){AccumulateLocal(light,false);}
    void Indirect(NativeSceneLight* light){R_ASSERT(consumers);consumers->Indirect(*light);}
    void AccumulateReflected(NativeSceneLight& light)override
    {
        Accumulator();++stats.visible_lights;light.xform_calc();scene.World(light.m_xform);
        scene.DrawContext().View(Device.mView);scene.Projection(Device.mProject);
        native_lighting::LocalInput input={};input.world=Matrix(light.m_xform);input.position=Vector(light.position);
        input.direction=Vector(light.direction);input.color={light.color.r,light.color.g,light.color.b};input.range=light.range;
        input.spatial={Vector(light.spatial.sphere.P),light.spatial.sphere.R};input.volume=native_lighting::LightVolume::Reflected;
        const auto frame=PacketFrame();input.source_sphere_fully_visible=frame.depth_bounds_supported&&frame.depth_bounds_enabled&&
            native_lighting::SourceDepthBoundsEligible(::Render->ViewBase,input.spatial);
        native_lighting::LocalPacket packet;native_lighting::BuildLocalPacket(frame,input,packet);
        NativeWorldLocalDrawDX11 draw;draw.volume=NativeWorldLocalDrawDX11::Point;Copy(draw.constants,packet.constants);
        draw.near_intersect=packet.near_intersect;
        draw.depth_bounds={packet.depth_bounds.enabled,packet.depth_bounds.minimum,packet.depth_bounds.maximum};
        Check(gpu.Reflected(draw)); // Source LEQUAL/ref1; no local marker increment.
    }
    void FlushShadowVisibility(NativeSceneLight* light){visibility.Flush(*light);}
    void ShadowFlushFailed(std::size_t i,NativeSceneLight* light){Msg("! Native light shadow query flush failed [%u] %p",u32(i),light);}
    native_sun::Plan Build(native_sun::Cascade cascade)
    {
        auto& sun=scene.Lights().Checked(*scene.Lights().sun_adapted);const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        sun_input.view=Matrix(Device.mView);sun_input.camera=Vector(Device.vCameraPosition);sun_input.sun_position=Vector(sun.position);sun_input.sun_direction=Vector(sun.direction);
        sun_input.aspect=Device.fASPECT;sun_input.environment_far=env.far_plane;sun_input.near_distance=ps_r2_sun_near;
        sun_input.near_border=ps_r2_sun_near_border;sun_input.tsm_projection=ps_r2_sun_tsm_projection;sun_input.map_size=profile.sun_shadow_size;
        sun_input.sector=scene.Level().LargestSector();
        native_sun::Plan plan;
        const bool stable_surface=profile.hardware_pcf && profile.fp16_blend &&
            !profile.static_sun && !profile.sun_filter && !sun_input.tsm && !sun_input.focus;
        sun_input.fov = stable_surface ? SunShadowCoverageFov() : Device.fFOV;
        if(cascade==native_sun::Cascade::Near){
            surface_split=stable_surface
                ?native_sun::SurfaceBlendRange(sun_input.near_distance,sun_input.environment_far)
                :native_sun::SurfaceSplit{};
            middle_split=stable_surface && middle_requested
                ?native_sun::SurfaceMiddleBlendRange(sun_input.near_distance,sun_input.environment_far)
                :native_sun::SurfaceSplit{};
        }
        if(stable_surface)native_sun::BuildSurface(sun_input,cascade,surface_split,plan,middle_split,&surface_grids[static_cast<std::size_t>(cascade)]);
        else native_sun::BuildPreliminary(sun_input,cascade,plan);
        return plan;
    }
    void VerifySpecialGraphEmpty(){R_ASSERT(!HasSpecial());}
    void ReserveCastersForReceivers(){casters.reserve(receivers.size());}
    void Recorder(bool enabled){scene.Host().SetRecorder(enabled?&casters:nullptr);}
    void Subspace(const native_sun::Plan& plan)
    {
        CFrustum f=Frustum(plan);Fmatrix matrix=Matrix(plan.cull);Fvector cop=Vector(plan.cull_cop);
        auto* sector=plan.sector==UINT32_MAX?nullptr:scene.Level().Portals().Sectors[plan.sector];
        scene.Host().Subspace(sector,f,matrix,cop,true);
    }
    void AddAllSectorRoots(const native_sun::Plan& plan)
    {
        CFrustum f=Frustum(plan);
        for(auto* s:scene.Level().Portals().Sectors){::Render->View=&f;scene.Host().AddGeometry(scene.Level().Visual(s->visual));}
        ::Render->View=nullptr;
    }
    void FinalizeFar(native_sun::Plan& plan)
    {
        std::vector<native_scene::Box> c,r;c.reserve(casters.size());r.reserve(receivers.size());
        for(const auto& b:casters)c.push_back(Box(b));for(const auto& b:receivers)r.push_back(Box(b));
        native_sun::FinalizeFar(sun_input,{c.data(),c.size()},{r.data(),r.size()},plan);
    }
    void Publish(const native_sun::Plan& plan){sun_plan=plan;}
    void ClearReceiverCasterBounds(){receivers.clear();casters.clear();}
    RECT SunContactRect(const native_sun::Plan& plan, unsigned size) const
    {
        const Fmatrix light=Matrix(plan.combine);
        Fmatrix camera;
        camera.invert(Device.mView);
        RECT rect={LONG(size),LONG(size),0,0};
        // Orthographic XY extrema of a convex camera frustum occur at its
        // corners. Render only the part of the near cascade the camera sees.
        for (float z : {0.f,surface_split.end})
            for (float y : {-1.f,1.f})
                for (float x : {-1.f,1.f}) {
                    Fvector eye,world,ndc;
                    eye.set(z*x/Device.mProject._11,z*y/Device.mProject._22,z);
                    camera.transform_tiny(world,eye);
                    light.transform(ndc,world);
                    const float u=(.5f+.5f*ndc.x)*size, v=(.5f-.5f*ndc.y)*size;
                    rect.left=_min(rect.left,LONG(floorf(u))-3);
                    rect.right=_max(rect.right,LONG(ceilf(u))+3);
                    rect.top=_min(rect.top,LONG(floorf(v))-3);
                    rect.bottom=_max(rect.bottom,LONG(ceilf(v))+3);
                }
        rect.left=_max(0L,rect.left); rect.top=_max(0L,rect.top);
        rect.right=_min(LONG(size),rect.right); rect.bottom=_min(LONG(size),rect.bottom);
        return rect;
    }
    void BeginShadow(native_sun::Cascade cascade,const native_sun::Plan& plan)
    {
        EndShadow();const std::int32_t rect[]={plan.min_x,plan.min_y,plan.max_x,plan.max_y};
        Check(gpu.ClearShadowDepth(cascade==native_sun::Cascade::Near?rect:nullptr,true));
        auto pass=ShadowTarget(true);pass.cull=cascade!=native_sun::Cascade::Near&&profile.hardware_shadow?2:3;
        pass.near_sun_pcf_bias = cascade == native_sun::Cascade::Near && profile.hardware_shadow && profile.hardware_pcf;
        if (pass.near_sun_pcf_bias && surface_split.begin>0) {
            auto& region=sun_contact_region;
            region.bounds=SunContactRect(plan,pass.target_width);
            const LONG width=region.bounds.right-region.bounds.left;
            const LONG height=region.bounds.bottom-region.bounds.top;
            if (width>0 && height>0) {
                const Fmatrix light=Matrix(plan.combine);
                const float size=float(pass.target_width);
                const Fvector axis={light._11,light._21,light._31};
                const float texelsPerMetre=.5f*size*axis.magnitude();
                // Keep the established world texel density independently of lens,
                // yaw and receiver distance. The light-space window moves only
                // in whole contact texels, centred on the camera in world space.
                const float tanY=tanf(deg2rad(SunShadowCoverageFov())*.5f);
                const float tanX=tanY/Device.fASPECT;
                const float diagonal2=tanX*tanX+tanY*tanY;
                const float diameter=14.f*_max(2.f*sqrtf(diagonal2),sqrtf(1.f+diagonal2));
                const float span=diameter*texelsPerMetre+10.f;
                const float cap=_min(4.f,16384.f/size);
                region.zoom=_max(1.f,floorf(8.f*_min(cap,(size-2.f)/span))/8.f);
                // Carry the contact grid in its own texels. The rasterizer
                // and receiver share these offsets, including the flipped Y.
                const float scale = .5f * size * region.zoom;
                const auto eye = Vector(Device.vCameraPosition);
                auto offset = [&](native_sun::SurfaceGrid::Axis& grid, const native_scene::Vec3& basis,
                                  double origin) {
                    const double centre = double(basis.x)*eye.x + double(basis.y)*eye.y +
                        double(basis.z)*eye.z + origin*region.zoom;
                    const double anchor = (origin + .5) * region.zoom - grid.AdvancePhase(basis, eye);
                    return float(floor(.5 + .5*size - centre) + floor(anchor) + .5 - anchor);
                };
                region.offset_x = offset(contact_grid.x, {scale*light._11, scale*light._21, scale*light._31},
                    (.5 + .5*light._41) * size);
                region.offset_y = offset(contact_grid.y, {-scale*light._12, -scale*light._22, -scale*light._32},
                    (.5 - .5*light._42) * size);
                const float z=region.zoom;
                // Include neighbouring caster texels for the silhouette reconstruction.
                constexpr LONG guard = 12;
                region.bounds.left=_max(0L,LONG(floorf(region.bounds.left*z+region.offset_x))-guard);
                region.bounds.top=_max(0L,LONG(floorf(region.bounds.top*z+region.offset_y))-guard);
                region.bounds.right=_min(LONG(size),LONG(ceilf(region.bounds.right*z+region.offset_x))+guard);
                region.bounds.bottom=_min(LONG(size),LONG(ceilf(region.bounds.bottom*z+region.offset_y))+guard);
                region.edges=gpu.SunContactEdges();
                scene.DrawContext().GPU().SetSunContactTarget(gpu.BeginSunContact(),region);
            }
        }
        scene.DrawContext().BeginShadow(pass,Fidentity,Matrix(plan.combine));
    }
    void ShadowMatrices(const native_sun::Plan&){} // Bound with target in BeginShadow.
    void Details(){R_ASSERT(consumers);consumers->SunDetails();}
    void SetTranslucent(bool){} // No CPU consumer reads X.D.transluent in selected SoC.
    void BeginTranslucentShadow(native_sun::Cascade c,const native_sun::Plan& p){R_ASSERT(consumers);consumers->BeginTranslucentSun(c,p);}
    bool PrepareSunShafts(native_sun_shafts::Prepared& prepared)
    {
        native_sun_shafts::Input input;input.enabled=NativeSunShaftsEnabled()!=FALSE;
        input.sun_enabled=!profile.static_sun&&ps_r2_ls_flags.test(R2FLAG_SUN)!=FALSE;
        input.intensity=NativeSunShaftsIntensity();
        if(!input.enabled||!input.sun_enabled||input.intensity<=0)return false;
        // SoC surface lighting uses a lowered, adapted sun. Volume rays must
        // originate at the weather sun also used by the visible celestial disk.
        auto& original=scene.Lights().Checked(*scene.Lights().sun_original);
        auto& adapted=scene.Lights().Checked(*scene.Lights().sun_adapted);
        Fvector eye;Device.mView.transform_dir(eye,original.direction);
        input.sun_direction_eye[0]=eye.x;input.sun_direction_eye[1]=eye.y;input.sun_direction_eye[2]=eye.z;
        input.sun_color[0]=adapted.color.r;input.sun_color[1]=adapted.color.g;input.sun_color[2]=adapted.color.b;
        input.far_plane=g_pGamePersistent->Environment().CurrentEnv.far_plane;
        input.projection_x=Device.mProject._11;input.projection_y=Device.mProject._22;
        return native_sun_shafts::Prepare(input,prepared);
    }
    native_sun::Plan BuildSunShaftsPlan(float ray_far, unsigned resolution)
    {
        auto& original=scene.Lights().Checked(*scene.Lights().sun_original);
        native_sun::Input input={};input.view=Matrix(Device.mView);input.camera=Vector(Device.vCameraPosition);
        input.sun_position=Vector(original.position);input.sun_direction=Vector(original.direction);
        input.fov=SunShadowCoverageFov();input.aspect=Device.fASPECT;
        input.environment_far=ray_far;input.near_distance=ray_far;
        input.near_border=ps_r2_sun_near_border;input.map_size=resolution;
        input.tsm=false;input.focus=false;input.sector=scene.Level().LargestSector();
        native_sun::Plan plan;native_sun::BuildPreliminary(input,native_sun::Cascade::Near,plan);
        // Lock the volume map to a world-space texel grid. The legacy Near
        // snap follows the camera and does not stabilize stationary casters.
        Fmatrix combined=Matrix(plan.combine);Fvector origin;origin.set(0,0,0);
        combined.transform(origin);
        const float map_size=float(resolution);
        const float pixel_x=(origin.x*.5f+.5f)*map_size;
        const float pixel_y=(-origin.y*.5f+.5f)*map_size;
        Fvector shift;shift.set((floorf(pixel_x)-pixel_x)*2.f/map_size,
            -(floorf(pixel_y)-pixel_y)*2.f/map_size,0);
        Fmatrix adjust;adjust.translate(shift);combined.mulA_44(adjust);
        plan.cull=plan.combine=Matrix(combined);
        // The volume consumes the complete map. Its PCF guard must never
        // expose stale adapted-sun pixels outside a partially cleared rect.
        plan.min_x=plan.min_y=0;plan.max_x=plan.max_y=s32(resolution);
        return plan;
    }
    void BeginVolumeShadow(const native_sun::Plan& plan)
    {
        EndShadow();
        if(writing_water_direct){
            const auto d=device.BorrowedView();
            d.context->ClearDepthStencilView(water_direct.target,D3D11_CLEAR_DEPTH,1.f,0);
            NativeWorldGeometryDX11::ShadowPass pass;
            pass.depth=water_direct.target;pass.width=pass.height=water_direct.size;
            pass.target_width=pass.target_height=water_direct.size;
            pass.cull=1;pass.fixed_cull=true;pass.color_write_mask=0;
            scene.DrawContext().BeginShadow(pass,Fidentity,Matrix(plan.combine));
            return;
        }
        Check(gpu.ClearShadowDepth(nullptr,true));
        // Air is shadowed by either side of thin/open terrain and foliage.
        // Keep surface Near/Far culling unchanged; alpha testing still applies.
        auto pass=ShadowTarget(true);pass.cull=1;pass.fixed_cull=true;
        scene.DrawContext().BeginShadow(pass,Fidentity,Matrix(plan.combine));
    }
    void RenderSunShafts(const native_sun::Plan& plan,const native_sun_shafts::Prepared& prepared)
    {
        NativeWorldSunShaftsDX11::Frame frame;frame.id=Device.dwFrame;frame.width=Device.dwWidth;frame.height=Device.dwHeight;
        const bool shared=water_direct_frame==Device.dwFrame;
        frame.shadow_size=shared?water_direct.size:profile.sun_shadow_size;
        frame.hardware_shadow=shared || profile.hardware_shadow;
        native_lighting::BuildVolumeShadowMatrix(Matrix(Device.mView),plan.combine,frame.shadow_size,
            ps_r2_sun_depth_near_scale,ps_r2_sun_depth_near_bias,frame.shadow);
        R_ASSERT(native_sun_shafts::FiniteRange(frame.shadow,16));
        std::copy(prepared.inverse_projection,prepared.inverse_projection+2,frame.inverse_projection);
        std::copy(prepared.sun_color,prepared.sun_color+3,frame.sun_color);frame.intensity=prepared.intensity;frame.ray_far=prepared.ray_far;
        const auto g=scene.DrawContext().GPU().BorrowedTargets();
        const auto shadow=shared?water_direct.view.depth:gpu.BorrowedShadowTargets(true).depth;
        const auto jitter=gpu.BorrowedJitter0();
        const HRESULT rendered=shafts.Render(frame,g.position,g.depth,shadow,jitter.texture,jitter.sampler);
        R_ASSERT2(SUCCEEDED(rendered),shafts.LastDiagnostic());
        scene.DrawContext().GPU().InvalidateBindings();core.InvalidateBindings();
    }
    void ClearWaterDirect()
    {
        if(water_direct_frame!=0xffffffffu)
            scene.DrawContext().GPU().SetWaterDirectView({});
        water_direct_frame=0xffffffffu;
    }
    // Called once before either deferred sun cascade. Local lights are free
    // to recycle their depth atlas afterwards; the water view stays valid.
    void CaptureWaterDirect()
    {
        const auto grid=rain.BorrowedLevelWater();
        if(!grid.lookup)return;
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        if(env.sun_dir.y>=0 || env.sun_color.square_magnitude()<=1e-10f)return;
        const float bounds[]={grid.x,grid.min_y-NativeWorldSunDrawDX11::Water::MaxDepth,grid.z,
            grid.x+grid.width/grid.inverse_cell,grid.max_y+.1f,grid.z+grid.height/grid.inverse_cell};
        u32 mask=::Render->ViewBase.getMask();
        if(::Render->ViewBase.testAABB(bounds,mask)==fcvNone)return;

        native_sun_shafts::Prepared shafts_frame;
        const bool shares_shafts=PrepareSunShafts(shafts_frame);
        // The map must include all visible water and, when shared, the entire
        // air volume. Upstream casters are collected by the extruded sun frustum.
        const auto& e=Device.vCameraPosition;const auto& v=Device.vCameraDirection;
        const float x=v.x<0?bounds[0]:bounds[3],y=v.y<0?bounds[1]:bounds[4],z=v.z<0?bounds[2]:bounds[5];
        const float reach=(x-e.x)*v.x+(y-e.y)*v.y+(z-e.z)*v.z+2.f;
        const float far_limit=_min(env.far_plane,_max(4.f,reach));
        const float far_depth=shares_shafts?_max(shafts_frame.ray_far,far_limit):far_limit;
        const unsigned resolution=shares_shafts?profile.sun_shadow_size : _min(profile.sun_shadow_size,1024u);
        const auto d=device.BorrowedView();
        const HRESULT hr=water_direct.Ensure(d.device,resolution);
        R_ASSERT2(SUCCEEDED(hr),"Original sun/moon water shadow target allocation failed");
        water_direct_plan=BuildSunShaftsPlan(far_depth,resolution);
        const bool normal=!scene.ShadowPhase();
        auto settings=SunSettings();
        // Colored transparent glass transmits light. Opaque and alpha-tested
        // casters both write depth, including backs of single-sided roofs.
        settings.translucent=false;
        settings.ignore_portals=true;
        writing_water_direct=true;
        native_sun::RenderVolumeShadow(*this,settings,water_direct_plan);
        writing_water_direct=false;
        RestoreCameraMatrices();scene.ConfigurePhase(normal,true,false);

        float constants[20]={};
        native_lighting::BuildVolumeShadowMatrix(Matrix(Fidentity),water_direct_plan.combine,resolution,
            1.f,-.00001f,constants);
        constants[16]=float(resolution);
        d.context->UpdateSubresource(water_direct.view.constants,0,nullptr,constants,0,0);
        water_direct_frame=Device.dwFrame;
        scene.DrawContext().GPU().SetWaterDirectView(water_direct.view);
    }
    void PrepareCaustics(NativeWorldSunDrawDX11::Water& water)
    {
        if(!gpu.UsesWaterCaustics() || water_direct_frame!=Device.dwFrame)return;
        const auto grid=rain.BorrowedLevelWater();
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        const auto& light=scene.Lights().Checked(*scene.Lights().sun_original);
        auto& c=water.constants;
        const auto& water_weather=scene.DrawContext().WaterWeather();
        const float gain=1.f-clampr(water_weather.weather[0],0.f,1.f);
        if(gain<=0 || !grid.lookup)return;
        if(!caustic_vertical)caustic_vertical=core.AcquireTexture("r4\\water\\caustics_vertical");
        if(!caustic_horizontal)caustic_horizontal=core.AcquireTexture("r4\\water\\caustics_horizontal");
        if(!caustic_water_normal)caustic_water_normal=core.AcquireTexture("water\\water_normal");
        core.PrepareTexture(*caustic_vertical,Device.dwTimeContinual);
        core.PrepareTexture(*caustic_horizontal,Device.dwTimeContinual);
        core.PrepareTexture(*caustic_water_normal,Device.dwTimeContinual);
        water.vertical=core.TextureView(*caustic_vertical);
        water.horizontal=core.TextureView(*caustic_horizontal);
        water.ripple_normal=core.TextureView(*caustic_water_normal);
        if(!water.vertical||!water.horizontal)return;
        std::copy_n(water_weather.weather,4,c.weather);
        const auto travel=native_water::CausticTravel(caustic_clock.Read(Device.dwTimeContinual),
            core.TextureSequencePeriodMs(*caustic_water_normal));
        c.ripple_animation[0]=travel.vertical;
        c.ripple_animation[1]=travel.horizontal;
        c.ripple_animation[3]=water_weather.phase[3];
        c.sun_direction[3]=float(water_weather.rain_epoch);
        c.irradiance[3]=Device.fTimeGlobal; // Same texture animation clock as the forward water vertices.
        water.grid=grid;water.direct=water_direct.view;
        Fmatrix inverse;inverse.invert(Device.mView);
        for(unsigned r=0;r<3;++r)for(unsigned col=0;col<4;++col)c.eye_to_world[r*4+col]=inverse.m[col][r];
        c.grid[0]=grid.x;c.grid[1]=grid.z;c.grid[2]=grid.inverse_cell;c.grid[3]=gain;
        c.limits[0]=float(grid.width);c.limits[1]=float(grid.height);
        c.limits[2]=grid.min_y-water.MaxDepth;c.limits[3]=grid.max_y;
        c.sun_direction[0]=light.direction.x;c.sun_direction[1]=light.direction.y;c.sun_direction[2]=light.direction.z;
        c.irradiance[0]=env.sun_color.x;c.irradiance[1]=env.sun_color.y;c.irradiance[2]=env.sun_color.z;
        native_rain::CameraProjection(Device.mProject.m,c.projection);
    }
    void AccumulatePhase(native_lighting::SunPhase phase)
    {
        Accumulator();auto& light=scene.Lights().Checked(*scene.Lights().sun_adapted);
        native_lighting::SunInput input={sun_plan.combine,Vector(light.direction),{light.color.r,light.color.g,light.color.b}};
        auto packet_frame=PacketFrame(true);
        const auto split=phase==native_lighting::SunPhase::Far && middle_split.end>0
            ?middle_split:surface_split;
        packet_frame.sun_blend_begin=split.begin;packet_frame.sun_blend_end=split.end;
        packet_frame.sun_middle_end=middle_split.end;
        native_lighting::SunPacket packet;native_lighting::BuildSunPacket(packet_frame,input,phase,sun_state,packet);
        NativeWorldSunDrawDX11 draw;
        draw.phase=phase==native_lighting::SunPhase::Middle?NativeWorldSunDrawDX11::Far:NativeWorldSunDrawDX11::Phase(phase);
        Copy(draw.constants,packet.constants);
        if (packet.constants.lightmap[2] > 0) {
            // Screen-space sun vertices carry their own UVs. Jitter texgen is
            // unused by this pass and carries the checked camera projection.
            float projection[4];
            if (native_rain::CameraProjection(Device.mProject.m, projection))
                std::copy_n(projection, 4, draw.constants.texgen_jitter);
        }
        if (phase == native_lighting::SunPhase::Near && packet.constants.lightmap[2] > 0) {
            // The raw orthographic caster transform maps world metres to clip [-1,+1] in X and [0,1] in Z.
            const Fmatrix caster = Matrix(sun_plan.combine);
            const Fvector xAxis = {caster._11, caster._21, caster._31};
            const Fvector zAxis = {caster._13, caster._23, caster._33};
            const float dx = xAxis.magnitude();
            const float dz = zAxis.magnitude();
            if (dx > 0 && dz > 0 && packet_frame.near_scale > 0) {
                // In the Near sun pass m_lmap[1] is free. The first row remains the cascade blend interval.
                draw.constants.lightmap[4] = 1.f / dz;
                draw.constants.lightmap[5] = 2.f / (dx * float(profile.sun_shadow_size));
                draw.constants.lightmap[6] = packet_frame.near_scale;
                draw.constants.lightmap[7] = packet_frame.near_bias;
                // Stable Near uses no jitter texgen. A version marker keeps
                // this shader compatible with the earlier uncropped DSV.
                draw.constants.texgen_jitter[4] = sun_contact_region.zoom;
                draw.constants.texgen_jitter[5] = sun_contact_region.offset_x;
                draw.constants.texgen_jitter[6] = sun_contact_region.offset_y;
                draw.constants.texgen_jitter[7] = -131071.f;
                // Older shaders still recognize the crop; newer receivers can
                // also use contact outside the previous 14-metre camera frustum.
                draw.constants.texgen_jitter[8] = -131072.f;
                draw.constants.texgen_jitter[9] = gpu.SunContactEdges() ? 1.f : 0.f;
            }
        }
        if (profile.sun_temporal && packet.constants.lightmap[2] > 0) {
            if (phase == native_lighting::SunPhase::Near) {
                sun_history = {};
                const bool valid = history_frame != 0xffffffffu && Device.dwFrame == history_frame+1 &&
                    !Device.dwPrecacheFrame && Device.fTimeDelta > 0 && Device.fTimeDelta < .12f &&
                    history_sun.distance_to_sqr(light.direction) < .0004f &&
                    history_sun.distance_to_sqr(light.direction) > 0;
                if (valid) {
                    Fmatrix eye_to_world, reproject;
                    eye_to_world.invert(Device.mView);
                    reproject.mul(history_view_projection, eye_to_world);
                    for(unsigned r=0;r<4;++r) for(unsigned c=0;c<4;++c)
                        sun_history.previous_clip_from_eye[r*4+c]=reproject.m[c][r];
                    sun_history.params[0] = expf(-Device.fTimeDelta/.040f);
                }
                history_view_projection=Device.mFullTransform;
                history_sun=light.direction; history_frame=Device.dwFrame;
            }
            draw.history = sun_history;
            draw.history.params[1]=phase==native_lighting::SunPhase::Near ? 1.f :
                phase==native_lighting::SunPhase::Middle ? 2.f : 3.f;
            draw.history.params[2]=native_rain::HudDepth;
        }
        PrepareCaustics(draw.water);
        std::copy(packet.mask_direction,packet.mask_direction+4,draw.mask_direction);draw.clip_depth=packet.clip_depth;draw.marker=marker;
        draw.depth_bounds={packet.depth_bounds.enabled,packet.depth_bounds.minimum,packet.depth_bounds.maximum};draw.cloud_mask=cloud_mask;draw.continual_time=Device.dwTimeContinual;
        if(phase==native_lighting::SunPhase::Near)Check(gpu.SunMask(draw));Check(gpu.Sun(draw));
    }
    void Accumulate(native_sun::Cascade c){
        if(c==native_sun::Cascade::Middle)AccumulatePhase(native_lighting::SunPhase::Middle);
        else AccumulatePhase(c==native_sun::Cascade::Near?native_lighting::SunPhase::Near:native_lighting::SunPhase::Far);
    }
    void AccumulateFiltered(){AccumulatePhase(native_lighting::SunPhase::Luminance);}
    bool RainBounds()
    {
        if(rain_bounds_ready)return true;
        const auto& sectors=scene.Level().Portals().Sectors;
        bool found=false;double largest=-1;
        for(u32 index=0;index<sectors.size();++index){
            const Fbox& box=scene.Level().Visual(sectors[index]->visual)->vis.box;
            if(!native_rain::Finite(box.min.y)||!native_rain::Finite(box.max.y)||box.min.y>box.max.y)continue;
            if(!found){rain_min_y=box.min.y;rain_max_y=box.max.y;found=true;}
            else{rain_min_y=_min(rain_min_y,box.min.y);rain_max_y=_max(rain_max_y,box.max.y);}
            const double volume=double(box.max.x-box.min.x)*double(box.max.y-box.min.y)*double(box.max.z-box.min.z);
            if(volume>largest){largest=volume;rain_sector=index;}
        }
        rain_bounds_ready=found;return found;
    }
    void RenderRain()
    {
        auto& geometry=scene.DrawContext().GPU();
        geometry.SetWaterRainView({});
        gpu.SetSurfaceWetness(nullptr,Device.dwFrame);rain.InvalidateCoat();
        const auto& environment=g_pGamePersistent->Environment();
        const auto& env=environment.CurrentEnv;
        const float wet=environment.GetSurfaceWetness();
        const float puddles=environment.GetPuddleWater();
        const bool dry=wet<=0 && puddles<=NativeWorldRainDX11::MinPuddleWater
            && native_rain::EffectiveRain(env.rain_density)<=0 && !environment.HasObjectSurfaceWetness();
        const bool coat=NativeWetSurfacesEnabled() && !dry;
        const auto& waterWeather=scene.DrawContext().WaterWeather();
        const bool activeImpacts=waterWeather.weather[0]>0 && waterWeather.phase[3]<1;
        if(!coat){
            if(!activeImpacts)return;
            // With wet surfaces disabled, only build the atlas near actual level water.
            const auto grid=rain.BorrowedLevelWater();
            if(!grid.lookup || grid.inverse_cell<=0)return;
            const float radius=native_rain::HalfExtent;
            const auto& cam=Device.vCameraPosition;
            if(cam.x<grid.x-radius || cam.z<grid.z-radius ||
               cam.x>grid.x+grid.width/grid.inverse_cell+radius ||
               cam.z>grid.z+grid.height/grid.inverse_cell+radius ||
               cam.y<grid.min_y-radius || cam.y>grid.max_y+radius)return;
        }
        if(!RainBounds())return;
        native_rain::Map map;
        if(!native_rain::BuildMap(Device.vCameraPosition.x,Device.vCameraPosition.y,
            Device.vCameraPosition.z,rain_min_y,rain_max_y,map))return;
        static_assert(native_rain::ShadowSize==NativeWorldRainDX11::ShadowSize,"rain map dimensions");
        const bool normal_phase=!scene.ShadowPhase();
        VerifySpecialGraphEmpty();DisableHOM();scene.ConfigurePhase(false,true,false);Recorder(false);
        Fmatrix combined;std::memcpy(&combined,map.world_to_clip,sizeof(combined));
        CFrustum frustum;frustum.CreateFromMatrix(combined,FRUSTUM_P_ALL);
        Fvector origin;origin.set(map.centre_x,map.top,map.centre_z);
        // Clear Sky rain uses static occluders: character bodies must not
        // prevent their lower surfaces from receiving rain/runoff. Static
        // roofs remain occluders; moving objects are not rain shelters.
        scene.Host().Subspace(scene.Level().Portals().Sectors[rain_sector],frustum,combined,origin,false);
        // A roof remains a rain caster even when portals hide its sector from
        // this top-down observer. The shared marker prevents duplicate roots.
        for(auto* sector:scene.Level().Portals().Sectors){
            ::Render->View=&frustum;scene.Host().AddGeometry(scene.Level().Visual(sector->visual));
        }
        ::Render->View=nullptr;
        EndShadow();const HRESULT prepared=rain.PrepareShadow();
        R_ASSERT2(SUCCEEDED(prepared),rain.LastDiagnostic());
        NativeWorldGeometryDX11::ShadowPass pass;
        pass.depth=rain.BorrowedShadowTarget();
        pass.width=pass.height=pass.target_width=pass.target_height=native_rain::ShadowSize;
        pass.cull=1;pass.fixed_cull=true;
        scene.DrawContext().BeginShadow(pass,Fidentity,combined);
        if(HasNormal())scene.Host().RenderGraph(0);
        EndShadow();RestoreCameraMatrices();scene.ConfigurePhase(normal_phase,true,false);

        Fmatrix inverse_view,adjust,world_to_rain,eye_to_rain;
        inverse_view.invert(Device.mView);adjust.identity();
        // Native geometry adds (+1/N,-1/N) to clip XY: account for its
        // half-texel raster translation in this map's sampling transform.
        adjust._11=.5f;adjust._22=-.5f;
        adjust._41=adjust._42=.5f+.5f/native_rain::ShadowSize;
        world_to_rain.mul(adjust,combined);eye_to_rain.mul(world_to_rain,inverse_view);
        // Orthographic rain projection separates horizontal UV and vertical depth.
        const float exposure[8]={world_to_rain._11,world_to_rain._32,world_to_rain._41,world_to_rain._42,
            world_to_rain._23,world_to_rain._43-map.depth_bias,.5f/native_rain::ShadowSize,1.f};
        geometry.SetWaterRainView(rain.WaterExposure(exposure));
        if(!coat){
            geometry.InvalidateBindings();core.InvalidateBindings();
            return;
        }
        NativeWorldRainDX11::Frame frame;
        frame.frame_id=Device.dwFrame;
        for(u32 row=0;row<4;++row)for(u32 column=0;column<4;++column){
            frame.eye_to_world[row*4+column]=inverse_view.m[column][row];
            frame.eye_to_rain[row*4+column]=eye_to_rain.m[column][row];
            frame.world_to_eye[row*4+column]=Device.mView.m[column][row];
        }
        frame.wetness=wet;frame.rain_density=native_rain::Density(env.rain_density);
        frame.puddle_water=puddles;
        frame.object_wetness_active=environment.HasObjectSurfaceWetness();
        native_rain::WorldWind(env.wind_direction,env.wind_velocity,frame.wind);
        native_rain::CameraProjection(Device.mProject.m,frame.projection);
        frame.time=Device.fTimeGlobal;frame.fade_start=native_rain::FadeStart;
        frame.fade_end=native_rain::FadeEnd;frame.depth_bias=map.depth_bias;
        if(!rain_splash)rain_splash=core.AcquireTexture("r4\\rain\\splash_atlas");
        if(!rain_flowing)rain_flowing=core.AcquireTexture("r4\\rain\\flowing");
        core.PrepareTexture(*rain_splash,Device.dwTimeContinual);
        core.PrepareTexture(*rain_flowing,Device.dwTimeContinual);
        const HRESULT applied=rain.Apply(frame,scene.DrawContext().GPU().BorrowedTargets(),core.TextureView(*rain_splash),core.TextureView(*rain_flowing));
        R_ASSERT2(SUCCEEDED(applied),rain.LastDiagnostic());
        if(applied==S_OK)gpu.SetSurfaceWetness(rain.BorrowedCoat(Device.dwFrame,Device.dwWidth,Device.dwHeight),Device.dwFrame);
        scene.DrawContext().GPU().InvalidateBindings();core.InvalidateBindings();
    }
    void RestoreCameraMatrices(){scene.World(Fidentity);scene.DrawContext().View(Device.mView);scene.Projection(Device.mProject);}
    native_sun::PassSettings SunSettings()const{return {profile.translucent_shadows,ps_r2_ls_flags.test(R2FLAG_SUN_IGNORE_PORTALS)!=FALSE,ps_r2_ls_flags.test(R2FLAG_SUN_DETAILS)!=FALSE,profile.sun_filter,sun_input.tsm || sun_input.focus};}
};
NativeWorldLightPasses::NativeWorldLightPasses(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& c):impl_(new Impl(s,d,c)){}
NativeWorldLightPasses::~NativeWorldLightPasses()
{
    BeforeLevelUnload();impl_->scene.Lights().SetLifecycle(nullptr);impl_->queries.Destroy();
    for(auto& p:impl_->projectors)for(auto*& texture:p.second.textures)impl_->core.ReleaseTexture(texture);
    impl_->core.ReleaseTexture(impl_->cloud_mask);impl_->core.ReleaseTexture(impl_->default_spot);delete impl_;
}
void NativeWorldLightPasses::Create(const NativeWorldLightingProfileDX11& profile,bool dbt,bool defer_queries)
{
    R_ASSERT(!impl_->created);impl_->profile=profile;impl_->dbt=dbt;
    impl_->middle_requested=strstr(Core.Params,"-r4_sun_middle")!=nullptr;
    impl_->Check(impl_->gpu.Create(profile,RandomInt,nullptr));impl_->Check(impl_->gpu.SetMipBias(ps_r2_tf_Mipbias));impl_->Check(impl_->gpu.Resize(Device.dwWidth,Device.dwHeight));
    impl_->cloud_mask=impl_->core.AcquireTexture("sunmask");impl_->default_spot=impl_->core.AcquireTexture("lights\\lights_spot01");
    impl_->scene.Lights().SetLifecycle(impl_);impl_->created=true;
    if(!defer_queries)CreateQueries();
}
void NativeWorldLightPasses::CreateQueries(){impl_->QueryCheck(impl_->queries.Create());impl_->queries.SetWaitSleep(ps_r2_wait_sleep);}
void NativeWorldLightPasses::ResetBegin()
{
    impl_->static_jobs.Cancel();
    impl_->gpu_metrics.Reset();
    if(!impl_->created)return;
    impl_->scene.DrawContext().GPU().SetWaterRainView({});
    impl_->ClearWaterDirect();impl_->water_direct.Release();
    impl_->ClearLocalVisibility();impl_->EndShadow();impl_->gpu.SetSurfaceWetness(nullptr,Device.dwFrame);impl_->shafts.ReleaseTargets();impl_->rain.ReleaseTargets();
    for(std::size_t i=0;i<impl_->scene.Lights().last_frame.size();++i)if(auto* light=impl_->scene.Lights().last_frame[i])
        try{impl_->visibility.Reset(*light);}catch(...){impl_->ShadowFlushFailed(i,light);}
    impl_->scene.Lights().last_frame.clear();impl_->gpu.ReleaseTargets();impl_->queries.Destroy(true);impl_->accumulator_frame=0xffffffffu;
}
void NativeWorldLightPasses::ResetEnd(){if(impl_->created){impl_->QueryCheck(impl_->queries.Create(2*768,true));impl_->Check(impl_->gpu.ResetSourceTargets(RandomInt,nullptr));impl_->Check(impl_->gpu.SetMipBias(ps_r2_tf_Mipbias));impl_->Check(impl_->gpu.Resize(Device.dwWidth,Device.dwHeight));}}
void NativeWorldLightPasses::BeforeLevelUnload()
{
    impl_->surface_grids = {};
    impl_->contact_grid = {};
    impl_->history_frame = 0xffffffffu;
    impl_->static_jobs.Cancel();
    impl_->gpu_metrics.Reset();
    if(!impl_->created)return;
    impl_->ClearLocalVisibility();
    impl_->cpu_metrics.Flush();
    impl_->scene.DrawContext().GPU().SetWaterRainView({});
    impl_->ClearWaterDirect();impl_->water_direct.Release();
    impl_->planar_patches.clear();
    impl_->rain.ReleaseLevelWater();
    impl_->scene.DrawContext().GPU().ReleaseLevelShoreMap();
    impl_->core.ReleaseTexture(impl_->caustic_vertical);
    impl_->core.ReleaseTexture(impl_->caustic_horizontal);
    impl_->core.ReleaseTexture(impl_->caustic_water_normal);
    impl_->gpu.SetSurfaceWetness(nullptr,Device.dwFrame);impl_->shafts.ReleaseTargets();impl_->rain.ReleaseTargets();
    impl_->rain_bounds_ready=false;impl_->core.ReleaseTexture(impl_->rain_splash);impl_->core.ReleaseTexture(impl_->rain_flowing);
    // Source level_Unload lets each light's smapvis destructor flush once.
    // A frame-wide pre-flush here leaves query_frame unchanged and makes the
    // following Retiring callback consume the already-retired query ID again.
    impl_->scene.Lights().last_frame.clear();
    impl_->normal.clear();impl_->pending.clear();impl_->receivers.clear();impl_->casters.clear();
}
void NativeWorldLightPasses::LoadLevelWater()
{
    std::vector<native_rain::WaterTriangle> water;
    for (const auto* visual : impl_->scene.Level().Visuals())
        CollectWater(NativeVisualData(visual)->Data(),impl_->scene.Materials(),water);
    // Keep distinct lakes and stacked water separate. Bucket small triangles at load time.
    typedef std::tuple<int,int,int> PatchKey;
    std::map<PatchKey,Impl::WaterPatch> patches;
    for(const auto& t : water) {
        const auto& a=t.p[0]; const auto& b=t.p[1]; const auto& c=t.p[2];
        const float lo=std::min(a.y,std::min(b.y,c.y)), hi=std::max(a.y,std::max(b.y,c.y));
        if(hi-lo>.08f || t.transmission<=0.f) continue;
        const float height=(a.y+b.y+c.y)/3.f;
        PatchKey key(int(std::floor((a.x+b.x+c.x)/96.f)),int(std::floor((a.z+b.z+c.z)/96.f)),
            int(std::floor(height*16.f+.5f)));
        auto& patch=patches[key];
        if(patch.area==0.f) { patch.bounds.invalidate(); patch.height=height; }
        for(const auto& p:t.p) patch.bounds.modify(p.x,p.y,p.z);
        patch.area+=.5f*std::abs((b.x-a.x)*(c.z-a.z)-(c.x-a.x)*(b.z-a.z));
    }
    impl_->planar_patches.clear();
    for(auto& entry:patches) {
        entry.second.bounds.min.y-=.12f; entry.second.bounds.max.y+=.12f;
        impl_->planar_patches.push_back(entry.second);
    }
    std::vector<native_rain::WaterTriangle> bed;
    if(!water.empty()) {
        Fbox bounds;bounds.invalidate();
        for(const auto& tri:water)for(const auto& p:tri.p)bounds.modify(p.x,p.y,p.z);
        for(const auto* visual:impl_->scene.Level().Visuals())
            CollectBasin(NativeVisualData(visual)->Data(),impl_->scene.Materials(),bounds,bed);
    }
    const HRESULT hr = impl_->rain.SetLevelWater(water,bed);
    R_ASSERT2(SUCCEEDED(hr),impl_->rain.LastDiagnostic());
    auto& geometry=impl_->scene.DrawContext().GPU();
    geometry.ReleaseLevelShoreMap();
    if (water.empty()) return;
    native_water::ShoreMap shore(water);
    if(g_pGameLevel){
        auto* model=g_pGameLevel->ObjectSpace.GetStaticModel();
        const auto* triangles=model->get_tris();
        const auto* vertices=model->get_verts();
        const int count=model->get_tris_count();
        for(int i=0;i<count;++i){
            native_model::Float3 land[3];
            for(unsigned j=0;j<3;++j){
                const auto& v=vertices[triangles[i].verts[j]];
                land[j]={v.x,v.y,v.z};
            }
            shore.AddLandTriangle(land);
        }
    }
    shore.Finish();
    const float u=1.f/(shore.width*shore.cell), v=1.f/(shore.height*shore.cell);
    const float world_to_uv[4]={u,v,-shore.x*u,-shore.z*v};
    const HRESULT shore_hr=geometry.SetLevelShoreMap(shore.pixels.data(),shore.width,shore.height,world_to_uv);
    if(FAILED(shore_hr)) Msg("! R4 water: shore distance texture unavailable (0x%08x)",unsigned(shore_hr));
}
bool NativeWorldLightPasses::VisiblePlanarWater(float& height,float& nearest) const
{
    const Fvector& eye=Device.vCameraPosition;
    float best=0.f;
    for(auto& patch:impl_->planar_patches) {
        if(eye.y+.05f<patch.height) continue;
        u32 mask=::Render->ViewBase.getMask();
        if(::Render->ViewBase.testAABB(patch.bounds.data(),mask)==fcvNone) continue;
        const auto& b=patch.bounds;
        Fvector close=eye;
        close.x=std::max(b.min.x,std::min(close.x,b.max.x));
        close.y=patch.height;
        close.z=std::max(b.min.z,std::min(close.z,b.max.z));
        const float d2=eye.distance_to_sqr(close);
        const float score=patch.area/(1.f+d2);
        if(score<=best || !impl_->scene.Level().HOM().visible(patch.bounds)) continue;
        best=score; height=patch.height; nearest=std::sqrt(d2);
    }
    return best>0.f;
}
void NativeWorldLightPasses::WaitPreviousFrame()
{
    auto& p=*impl_;
    p.queries.SetWaitSleep(ps_r2_wait_sleep);
    auto& metrics=p.cpu_metrics;
    metrics.recording=metrics.enabled;
    metrics.MeasureQuery(metrics.event,p.queries,[&](){p.QueryCheck(p.queries.WaitPreviousFrame());});
}
void NativeWorldLightPasses::PreparePackages()
{
    impl_->gpu_metrics.BeginFrame(Device.dwFrame);
    impl_->ClearWaterDirect();
    impl_->queries.SetWaitSleep(ps_r2_wait_sleep);
    impl_->Check(impl_->gpu.SetMipBias(ps_r2_tf_Mipbias));
    const auto issued=impl_->queries.ReadStatistics().issued;
    native_lighting::PreparePackages(impl_->scene.Lights().package,impl_->normal,impl_->pending,*impl_);
    // Submit real local queries now so the GPU can resolve them during the
    // independent passes before local shadows. Flush submits without waiting.
    if(impl_->queries.ReadStatistics().issued!=issued){
        auto* context=impl_->device.BorrowedView().context;
        auto& metrics=impl_->cpu_metrics;
        const u64 start=metrics.recording?LightCpuMetrics::Tick():0;
        context->Flush();
        if(metrics.recording)metrics.submit.Add(LightCpuMetrics::Tick()-start);
    }
    impl_->query_owners.DiscardMissing(Device.dwFrame,*impl_);
}
void NativeWorldLightPasses::FlushPreviousShadows(){native_lighting::FlushPreviousShadows(impl_->scene.Lights().last_frame,*impl_);}
void NativeWorldLightPasses::RenderRain(INativeWorldLightConsumers& consumers)
{
    impl_->consumers=&consumers;impl_->RenderRain();impl_->consumers=nullptr;
}
NativeLevelWaterViewDX11 NativeWorldLightPasses::BorrowedLevelWater() const
{
    return impl_->rain.BorrowedLevelWater();
}
bool NativeWorldLightPasses::StepWaterHeight(const Fvector& foot,float& surfaceY) const
{
    return impl_->rain.StepWaterHeight(foot.x,foot.y,foot.z,surfaceY);
}
ID3D11ShaderResourceView* NativeWorldLightPasses::BorrowedPuddleLayer() const
{
    return impl_->rain.BorrowedPuddleLayer(Device.dwFrame,Device.dwWidth,Device.dwHeight);
}
void NativeWorldLightPasses::RenderSun(INativeWorldLightConsumers& c,native_sun::Cascade cascade)
{
    if(cascade==native_sun::Cascade::Near){
        impl_->gpu_metrics.BeginPass(NativeLightGpuMetrics::WaterDirect);impl_->consumers=&c;
        impl_->CaptureWaterDirect();impl_->consumers=nullptr;
        impl_->gpu_metrics.EndPass(NativeLightGpuMetrics::WaterDirect);
    }
    const auto pass=cascade==native_sun::Cascade::Near?NativeLightGpuMetrics::SunNear:NativeLightGpuMetrics::SunFar;
    impl_->gpu_metrics.BeginPass(pass);
    impl_->consumers=&c;
    const auto settings=impl_->SunSettings();
    if(cascade==native_sun::Cascade::Far && impl_->middle_split.end>0)
        native_sun::Render(*impl_,settings,native_sun::Cascade::Middle);
    native_sun::Render(*impl_,settings,cascade);
    impl_->consumers=nullptr;
    impl_->gpu_metrics.EndPass(pass);
}
void NativeWorldLightPasses::RenderSunFiltered(INativeWorldLightConsumers& c)
{impl_->consumers=&c;native_sun::RenderFiltered(*impl_,impl_->SunSettings());impl_->consumers=nullptr;}
void NativeWorldLightPasses::BlendSun(){impl_->Check(impl_->gpu.SunBlend(impl_->marker));impl_->marker+=2;}
void NativeWorldLightPasses::RenderSunShafts(INativeWorldLightConsumers& consumers)
{
    auto& p=*impl_;native_sun_shafts::Prepared prepared;
    if(!p.PrepareSunShafts(prepared))return;
    p.gpu_metrics.BeginPass(NativeLightGpuMetrics::Shafts);
    if(p.water_direct_frame==Device.dwFrame){
        p.RenderSunShafts(p.water_direct_plan,prepared);
        p.gpu_metrics.EndPass(NativeLightGpuMetrics::Shafts);
        return;
    }
    const bool normal=!p.scene.ShadowPhase();
    const auto plan=p.BuildSunShaftsPlan(prepared.ray_far,p.profile.sun_shadow_size);
    p.consumers=&consumers;
    native_sun::RenderVolumeShadow(p,p.SunSettings(),plan);
    p.RenderSunShafts(plan,prepared);
    p.RestoreCameraMatrices();p.scene.ConfigurePhase(normal,true,false);
    p.consumers=nullptr;
    p.gpu_metrics.EndPass(NativeLightGpuMetrics::Shafts);
}
void NativeWorldLightPasses::CountVisibleSun(){++impl_->stats.visible_lights;}
void NativeWorldLightPasses::RenderLocal(INativeWorldLightConsumers& c,bool pending)
{
    auto& p=*impl_;
    auto& metrics=p.cpu_metrics;
    const u64 start=metrics.recording?LightCpuMetrics::Tick():0;
    const auto pass=pending?NativeLightGpuMetrics::LocalPending:NativeLightGpuMetrics::LocalNormal;
    p.gpu_metrics.BeginPass(pass);
    {
        // Drains every submitted ticket before level-owned inputs can expire,
        // including early exit from a scene/material callback.
        struct Scope
        {
            Impl& owner;
            ~Scope(){owner.static_jobs.Cancel();owner.consumers=nullptr;}
        } scope{p};
        p.consumers=&c;
        native_lighting::RenderLocalLights(pending?p.pending:p.normal,p,[&p](const auto& packed){
            p.static_jobs.Start(packed,p.scene.Host(),p.cpu_metrics,[&p](NativeSceneLight* light)->NativeSpotPlan&{return p.Spot(light);});
        });
    }
    p.gpu_metrics.EndPass(pass);
    if(metrics.recording){
        metrics.local_render.Add(LightCpuMetrics::Tick()-start);
        if(pending)metrics.EndFrame();
    }
}
void NativeWorldLightPasses::BeginAccumulator(INativeWorldLightConsumers& c){impl_->consumers=&c;impl_->Accumulator();impl_->consumers=nullptr;}
void NativeWorldLightPasses::BeginTranslucentSun(native_sun::Cascade,const native_sun::Plan&)
{
    auto& p=*impl_;R_ASSERT(p.profile.translucent_shadows&&p.scene.DrawContext().Active());
    const HRESULT mask=p.scene.DrawContext().GPU().SetShadowColorWriteMask(15);
    R_ASSERT2(SUCCEEDED(mask),p.scene.DrawContext().GPU().LastDiagnostic());
    p.Check(p.gpu.BeginTranslucentSun());p.scene.DrawContext().GPU().InvalidateBindings();p.core.InvalidateBindings();
}
void NativeWorldLightPasses::BeginTranslucentSpot(NativeSceneLight& light)
{
    auto& p=*impl_;R_ASSERT(p.profile.translucent_shadows&&p.scene.DrawContext().Active());
    const auto& spot=p.Spot(&light);const HRESULT mask=p.scene.DrawContext().GPU().SetShadowColorWriteMask(15);
    R_ASSERT2(SUCCEEDED(mask),p.scene.DrawContext().GPU().LastDiagnostic());
    const bool omni=light.flags.type==IRender_Light::OMNIPART;
    p.Check(p.gpu.BeginTranslucentSpot(spot.posX,spot.posY,spot.size,omni,omni?nullptr:p.Projector(light),Device.dwTimeContinual));
    p.scene.DrawContext().GPU().InvalidateBindings();p.core.InvalidateBindings();
}
void NativeWorldLightPasses::RenderIndirect(NativeSceneLight& light)
{NativeRenderIndirect(light,impl_->scene.Lights(),*impl_);}
void NativeWorldLightPasses::OptimizeCombineStencil(){if(impl_->profile.nv_stencil)impl_->Check(impl_->gpu.OptimizeStencil(1,255));}
void NativeWorldLightPasses::CompositeSunShafts(std::uint32_t frame,ID3D11ShaderResourceView* tonemap,ID3D11RenderTargetView* low)
{
    auto& p=*impl_;
    if(!NativeSunShaftsEnabled()||NativeSunShaftsIntensity()<=0){p.gpu_metrics.EndFrame();return;}
    const auto g=p.scene.DrawContext().GPU().BorrowedTargets();
    p.gpu_metrics.BeginPass(NativeLightGpuMetrics::ShaftsComposite);
    const HRESULT hr=p.shafts.Composite(frame,g.depth,tonemap,low);
    p.gpu_metrics.EndPass(NativeLightGpuMetrics::ShaftsComposite,hr==S_OK);
    p.gpu_metrics.EndFrame();
    R_ASSERT2(SUCCEEDED(hr),p.shafts.LastDiagnostic());
    if(hr==S_OK){p.scene.DrawContext().GPU().InvalidateBindings();p.core.InvalidateBindings();}
}
xr_vector<Fbox>* NativeWorldLightPasses::BeginSunReceiverCollection()
{
    // Capture the same projection options for the camera traversal and both sun passes.
    auto& input=impl_->sun_input;
    input={};
    input.tsm=ps_r2_ls_flags.test(R2FLAG_SUN_TSM)!=FALSE;
    input.focus=ps_r2_ls_flags.test(R2FLAG_SUN_FOCUS)!=FALSE;
    return input.tsm || input.focus ? &impl_->receivers : nullptr;
}
NativeWorldLightingDX11& NativeWorldLightPasses::GPU(){return impl_->gpu;}
NativeWorldQueriesDX11& NativeWorldLightPasses::Queries(){return impl_->queries;}
const NativeWorldLightPasses::Statistics& NativeWorldLightPasses::Stats()const{return impl_->stats;}
void NativeWorldLightPasses::ResetStats(){impl_->stats={};impl_->visibility.ResetStats();}
