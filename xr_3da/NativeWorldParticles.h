#pragma once
#include "NativeWorldMaterialSet.h"
class NativeWorldScene;
class IRender_Visual;
namespace NativePS {class Library;}

// Source particle definitions outlive levels and every active effect/group.
// Simulation remains in PAPI; this owner binds its CPU visuals to native GPU.
class NativeWorldParticles
{
public:
    struct Statistics {std::uint64_t draws=0,vertices=0,shadow_draws=0,distortion_draws=0;};
    explicit NativeWorldParticles(NativeWorldScene&);
    ~NativeWorldParticles();
    void Create();
    void ResetBegin();void ResetEnd();
    void PrepareMaterials();
    IRender_Visual* CreateVisual(const char* name);
    const native_scene::Element* Lookup(IRender_Visual&,u32 source_slot);
    NativePS::Library& Library();
    const Statistics& Stats()const;
private:
    struct Impl;Impl* impl_;
    NativeWorldParticles(const NativeWorldParticles&)=delete;
    NativeWorldParticles& operator=(const NativeWorldParticles&)=delete;
};
