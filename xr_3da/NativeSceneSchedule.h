#pragma once
#include "NativeSceneTraversal.h"
#include <algorithm>
#include <cstdint>

namespace native_scene
{
struct ScheduleState {std::uint32_t light_track=0;};
// Host supplies engine CPU services, not captured draw commands:
// QueryMainSpatial = q_frustum(O_ORDERED, RENDERABLE|LIGHT, current ViewBase).
// QuerySubspaceSpatial = q_frustum(O_ORDERED, RENDERABLE, current ViewBase).
// Both return mutable vectors of original spatial identities in source order.
// MainPortalTraversal passes HOM|SSA|FADE even for the forward call; Subspace
// passes flags0. GeometryRoot/FrustumCount/SetFrustum operate on native sectors.
// ObjectHomVisible performs literal vis copy -> world box transform -> HOM ->
// copy marker/accept_frame/hom_frame/hom_tested back, including a failed test.
// UpdateViewEntityROS/UpdateSpatialROS retain source nullable ROS checks.
template<class Host> class Schedule
{
    Host& host_;
    ScheduleState& state_;
    void StaticSectors()
    {
        const auto& sectors=host_.VisibleSectors();
        for(std::size_t i=0;i<sectors.size();++i)
        {
            const auto sector=sectors[i];
            const auto root=host_.GeometryRoot(sector);
            for(std::size_t f=0;f<host_.FrustumCount(sector);++f)
            {
                host_.SetFrustum(sector,f);
                host_.AddGeometry(root);
            }
        }
    }
public:
    Schedule(Host& host,ScheduleState& state):host_(host),state_(state) {}
    void Main(const typename Host::Matrix& view_projection,bool normal_phase)
    {
        host_.AdvanceMarker();
        if(host_.HasLastSector())
        {
            auto& objects=host_.QueryMainSpatial();
            const Vec3 camera=host_.Camera();
            std::sort(objects.begin(),objects.end(),[&](const typename Host::Spatial& a,const typename Host::Spatial& b)
            {
                const Vec3 x=host_.SpatialCenter(a),y=host_.SpatialCenter(b);
                const float d1=(x.x-camera.x)*(x.x-camera.x)+(x.y-camera.y)*(x.y-camera.y)+(x.z-camera.z)*(x.z-camera.z);
                const float d2=(y.x-camera.x)*(y.x-camera.x)+(y.y-camera.y)*(y.y-camera.y)+(y.z-camera.z)*(y.z-camera.z);
                return d1<d2;
            });
            host_.SetObject(typename Host::Object());
            if(normal_phase)
            {
                ++state_.light_track;
                std::uint32_t selected=UINT32_MAX;
                if(objects.size()) selected=state_.light_track%std::uint32_t(objects.size());
                host_.UpdateViewEntityROS();
                if(objects.size())host_.UpdateSpatialROS(objects[selected]);
            }
            host_.MainPortalTraversal(view_projection);
            StaticSectors();
            for(std::size_t i=0;i<objects.size();++i)
            {
                const auto spatial=objects[i];
                host_.UpdateSector(spatial);
                const auto sector=host_.CachedSector(spatial);
                if(!host_.HasSector(sector))continue;
                if(host_.IsLight(spatial))
                {
                    const float lod=host_.LightLOD(spatial);
                    if(lod>0.001f && host_.LightHomVisible(spatial))host_.AddLight(spatial);
                    continue;
                }
                if(!host_.SectorTouched(sector))continue;
                for(std::size_t f=0;f<host_.FrustumCount(sector);++f)
                {
                    if(!host_.SphereVisible(sector,f,spatial))continue;
                    if(host_.IsRenderable(spatial))
                    {
                        const auto object=host_.AsRenderable(spatial);
                        if(!host_.ObjectHomVisible(object))break;
                        host_.SetObject(object);
                        host_.RenderObject(object);
                        host_.SetObject(typename Host::Object());
                    }
                    break;
                }
            }
            if(normal_phase && host_.HasHUD())host_.RenderHUD();
        }
        else
        {
            host_.SetObject(typename Host::Object());
            if(normal_phase && host_.HasHUD())host_.RenderHUD();
        }
    }
    void Subspace(typename Host::Sector sector,const typename Host::Frustum& frustum,
        const typename Host::Matrix& combined,const Vec3& origin,bool dynamic,bool precise_portals=false)
    {
        host_.AdvanceMarker();
        const auto saved=host_.SaveViewBase();
        host_.InstallViewBase(frustum);
        if(precise_portals && host_.HasPortalModel())host_.PrecisePortals(origin);
        host_.SubspacePortalTraversal(sector,combined,origin);
        StaticSectors();
        if(dynamic)
        {
            host_.SetObject(typename Host::Object());
            auto& objects=host_.QuerySubspaceSpatial();
            for(std::size_t i=0;i<objects.size();++i)
            {
                const auto spatial=objects[i];
                const auto object_sector=host_.CachedSector(spatial);
                if(!host_.HasSector(object_sector))continue;
                if(!host_.SectorTouched(object_sector))continue;
                for(std::size_t f=0;f<host_.FrustumCount(object_sector);++f)
                {
                    host_.SetFrustum(object_sector,f);
                    if(!host_.SphereVisible(object_sector,f,spatial))continue;
                    const auto object=host_.AsRenderable(spatial);
                    if(!object)continue;
                    host_.RenderObject(object);
                }
            }
        }
        host_.RestoreViewBaseAndClearView(saved);
    }
};
}
