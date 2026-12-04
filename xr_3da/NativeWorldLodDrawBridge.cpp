// Engine ABI bridge: compile with the engine's normal PCH/exception policy.
#include "stdafx.h"
#include "NativeWorldLodDrawDX11.h"
#include "NativeSceneEngineHost.h"
#include "NativeSceneLod.h"
#include "NativeVisual.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"
#include <type_traits>

HRESULT NativeWorldLodDrawDX11::Render(NativeSceneEngineHost& scene,
    INativeWorldLodDrawContextDX11& context,bool setup_zb,bool clear)
{
    using EngineItem=NativeSceneEngineHost::LodItem;
    static_assert(std::is_standard_layout<EngineItem>::value,"engine LOD record offsets");
    static_assert(std::is_standard_layout<Source::Item>::value,"portable LOD record offsets");
    static_assert(std::is_trivially_copyable<EngineItem>::value,"borrowed source LOD record");
    static_assert(std::is_trivially_copyable<Source::Item>::value,"portable source LOD record");
    static_assert(sizeof(EngineItem)==sizeof(Source::Item),"source LOD record size");
    static_assert(offsetof(EngineItem,visual)==offsetof(Source::Item,visual),"source visual offset");
    static_assert(offsetof(EngineItem,distance_squared)==offsetof(Source::Item,distance_squared),"source key offset");
    static_assert(offsetof(EngineItem,ssa)==offsetof(Source::Item,ssa),"source SSA offset");
    struct Bridge
    {
        static HRESULT Read(void* owner,native_scene::VisualId id,native_scene::LodView& result,const char*& diagnostic)
        {
            auto& scene=*static_cast<NativeSceneEngineHost*>(owner);
            IRender_Visual* visual=scene.Visual(id);
            if(!visual){diagnostic="FLOD queue references a retired native visual";return E_INVALIDARG;}
            const NativeVisualOwner* data=NativeVisualData(visual);
            if(!data||data->Data().type!=native_scene::Lod){diagnostic="FLOD queue requires native FLOD data";return E_INVALIDARG;}
            const auto& sphere=visual->vis.sphere;
            result={{{sphere.P.x,sphere.P.y,sphere.P.z},sphere.R},data->Data().facets};
            return S_OK;
        }
        static int Floor(float value){return iFloor(value);}
        static void Clear(void* owner){static_cast<NativeSceneEngineHost*>(owner)->ClearLods();}
        static void DrawStats(std::uint32_t vertices,std::uint32_t primitives)
        {
            auto& s=NativeStatisticsDX11();++s.calls;s.verts+=vertices;s.polys+=primitives;
        }
        static void LodStats(std::uint32_t vertices){NativeStatisticsDX11().r.s_flora_lods.add(vertices);}
    };
    const auto& queue=scene.Lods();const auto& camera=Device.vCameraPosition;
    const auto& thresholds=scene.Thresholds().visuals;
    Source source;
    source.queue.data=reinterpret_cast<const unsigned char*>(queue.data());source.queue.count=queue.size();
    source.owner=&scene;source.camera={camera.x,camera.y,camera.z};
    source.lod_a=thresholds.lod_a;source.lod_b=thresholds.lod_b;
    source.read_lod=&Bridge::Read;source.floor=&Bridge::Floor;source.clear_lods=&Bridge::Clear;
    source.draw_statistics=&Bridge::DrawStats;source.lod_statistics=&Bridge::LodStats;
    return RenderSource(source,context,setup_zb,clear);
}
