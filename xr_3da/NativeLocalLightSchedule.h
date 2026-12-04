#pragma once
#include <algorithm>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace native_lighting
{
// Source r2_R_lights order. Host owns source spot transforms/atlas, graph,
// query visibility, shadow targets and accumulation. It must not reorder them.
struct NoStaticPreparation
{
    template<class Lights> void operator()(const Lights&) const {}
};
template<class Package,class Host,class PrepareStatic=NoStaticPreparation>
void RenderLocalLights(Package& lights,Host& h,PrepareStatic prepare_static={})
{
    using Pointer=typename std::remove_reference<decltype(lights.v_shadowed)>::type::value_type;
    auto& shadowed=lights.v_shadowed;
    for(std::uint32_t i=0;i<shadowed.size();++i){
        auto* light=shadowed[i];h.UpdateVisibility(light);
        if(!light->vis.visible){shadowed.erase(shadowed.begin()+i);--i;}
        else h.ComputeSpot(light);
    }
    std::vector<Pointer> refactored;refactored.reserve(shadowed.size());
    const std::uint32_t total=std::uint32_t(shadowed.size());
    for(std::uint16_t atlas_id=0;refactored.size()!=total;++atlas_id){
        h.ResetAtlas();
        std::sort(shadowed.begin(),shadowed.end(),[&](Pointer a,Pointer b){return h.Spot(a).size>h.Spot(b).size;});
        for(std::uint32_t test=0;test<shadowed.size();++test){
            auto* light=shadowed[test];
            if(h.Pack(light)){light->vis.smap_ID=atlas_id;refactored.push_back(light);shadowed.erase(shadowed.begin()+test);--test;}
        }
    }
    std::reverse(refactored.begin(),refactored.end());shadowed.assign(refactored.begin(),refactored.end());
    prepare_static(shadowed); // Packed order is now fixed; the first draw consumes back().
    h.HomDisable();
    while(!shadowed.empty()){
        std::vector<Pointer> accumulated;h.AtlasUsed();h.ClearSpotDepth();
        const std::uint16_t atlas_id=shadowed.back()->vis.smap_ID;
        while(!shadowed.empty()){
            auto* light=shadowed.back();if(light->vis.smap_ID!=atlas_id)break;
            shadowed.pop_back();h.RememberLastFrame(light);
            h.ShadowPhase();h.ShadowPriorities();h.VisibilityBegin(light);h.Subspace(light);
            const bool normal=h.HasNormal(),special=h.HasSpecial();
            if(normal||special){
                h.AtlasMerged();accumulated.push_back(light);h.BeginSpot(light);h.SpotMatrices(light);h.Graph(0);
                h.Spot(light).transluent=false;
                if(special){h.Spot(light).transluent=true;h.BeginTranslucentSpot(light);h.Graph(1);h.Sorted();}
            }else h.FinalClip();
            h.VisibilityEnd(light);h.DefaultPriorities();
        }
        h.Accumulator();h.HomDisable();
        if(!lights.v_point.empty()){
            auto* light=lights.v_point.back();lights.v_point.pop_back();h.UpdateVisibility(light);
            if(light->vis.visible){h.Point(light);h.Indirect(light);}
        }
        if(!lights.v_spot.empty()){
            auto* light=lights.v_spot.back();lights.v_spot.pop_back();h.UpdateVisibility(light);
            if(light->vis.visible){h.ComputeSpot(light);h.SpotLight(light);h.Indirect(light);}
        }
        for(auto* light:accumulated){h.SpotLight(light);h.Indirect(light);}
    }
    for(auto* light:lights.v_point){h.UpdateVisibility(light);if(light->vis.visible){h.Indirect(light);h.Point(light);}}
    lights.v_point.clear();
    for(auto* light:lights.v_spot){h.UpdateVisibility(light);if(light->vis.visible){h.ComputeSpot(light);h.Indirect(light);h.SpotLight(light);}}
    lights.v_spot.clear();
}
}
