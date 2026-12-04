#pragma once
#include "NativeModelData.h"
#include "NativeWorldMaterial.h"
#include "NativeWaterMaterial.h"
#include "NativeSceneGraph.h"
#include "NativeSceneOrder.h"

class NativeWorldMaterialLibrary;
class NativeRenderResourcesDX11;
class IRender_Visual;
struct NativeTextureDX11;

// CPU-only material registry. No mesh layout, GPU program compilation or
// legacy resource manager is required to select every source element.
class NativeWorldMaterialSet
{
public:
    struct ActiveSampler
    {
        std::string name;
        std::uint32_t source_stage;
        NativeTextureDX11* texture; // retained by this registry; borrowed here
    };
    struct SamplerState
    {
        native_world_material::Address address_u=native_world_material::Address::Wrap;
        native_world_material::Address address_v=native_world_material::Address::Wrap;
        native_world_material::Address address_w=native_world_material::Address::Wrap;
        native_world_material::Filter min_filter=native_world_material::Filter::Point;
        native_world_material::Filter mip_filter=native_world_material::Filter::None;
        native_world_material::Filter mag_filter=native_world_material::Filter::Point;
        bool projective=false;
        // U,V,W,min,mip,mag,projective. Unwritten source state is explicit;
        // defaults above describe a newly initialized source sampler.
        std::uint32_t written_fields=0;
    };
    struct PassRecord
    {
        const native_world_material::Element* recipe;
        unsigned pass;
        int skin;
        bool static_sun, detail_used, has_base_sampler;
        float base_texture_material;
        native_water::Profile water_profile = native_water::Profile::Generic;
        native_world_material::State state; // normalized final recorded state
        native_scene::GroupIdentity groups;
        std::vector<ActiveSampler> samplers; // source recipe acquisition order
        // Native G-buffer fixed slots, convenience only. CPU identity/ranking
        // always uses the complete source-stage list, including non-Gbuffer PS.
        NativeTextureDX11* textures[16];
        SamplerState sampler_states[16];
        std::uint64_t owner_identity; // constant/cache namespace; never an API handle
    };
    struct ElementRecord
    {
        native_scene::Element element;
        const native_world_material::Element* recipe;
        std::vector<const PassRecord*> passes;
    };
    NativeWorldMaterialSet(NativeWorldMaterialLibrary&,NativeRenderResourcesDX11&,
                           const native_world_material::Options&,bool static_sun);
    ~NativeWorldMaterialSet();
    NativeWorldMaterialSet(const NativeWorldMaterialSet&)=delete;
    NativeWorldMaterialSet& operator=(const NativeWorldMaterialSet&)=delete;
    bool LoadLevel(const std::vector<native_model::MaterialName>&,std::string& error);
    // Compile/resolve six CPU elements; also usable before attaching a visual.
    bool Prepare(const native_model::VisualData&,std::string& error);
    std::string CanonicalKey(const native_model::VisualData&);
    std::uint64_t OwnerIdentity()const;
    const native_scene::Element* Lookup(IRender_Visual&,std::uint32_t source_slot);
    const native_scene::Element* Lookup(const native_model::VisualData&,std::uint32_t source_slot);
    const ElementRecord* ElementRecordById(native_scene::ElementId) const;
    const PassRecord* PassForGroups(const native_scene::GroupIdentity&) const;
    native_scene::Span<native_scene::TextureRank> Textures(std::uint64_t identity) const;
    // Graph queues and draw references must be drained before Clear. IDs and
    // record addresses remain stable until this explicit lifetime boundary.
    void Clear();
    const char* LastDiagnostic() const;
private:
    struct Impl;
    Impl* impl_;
};
