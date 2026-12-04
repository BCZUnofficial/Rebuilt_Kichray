#pragma once
#include "NativeModelPool.h"
#include "NativeSceneVisibility.h"

class INativeLevelServices
{
public:
    virtual ~INativeLevelServices() = default;
    virtual void BeginLoad() = 0;
    virtual void LoadTitle(const char*) = 0;
    // Native material owner retains the required program/texture metadata.
    // This callback occupies the former level shader creation phase.
    virtual void LoadLevelMaterials(const std::vector<native_model::MaterialName>&) = 0;
    virtual void UnloadLevelMaterials() = 0;
    virtual void CreateLevelComponents() = 0;
    virtual void LoadLevelDetails() = 0;
    virtual void UnloadLevelDetails() = 0;
    virtual void DestroyLevelComponents() = 0;
    virtual void LoadLevelLights(IReader&) = 0;
    virtual void UnloadLevelLights() = 0;
    virtual void EndLoad() = 0;
};

// Geometry/visual/sector/HOM owner; source light phases are mandatory services.
// GeometryReady is not full-world-ready: gameplay and remaining effects have
// separate contracts. Component services preserve source load/unload positions.
class NativeWorldLevel
{
public:
    NativeWorldLevel(INativeModelRender&, native_scene_visibility::VisibilityHost&, INativeLevelServices&);
    ~NativeWorldLevel();
    NativeWorldLevel(const NativeWorldLevel&) = delete;
    NativeWorldLevel& operator=(const NativeWorldLevel&) = delete;
    void LoadGeometry(IReader& level, const CDB::MODEL* collision, const CDB::TRI* triangles, bool dedicated = false);
    void UnloadGeometry();
    bool GeometryReady() const { return geometry_ready_; }
    NativeModelPool& Models() { return models_; }
    native_scene_visibility::PortalScene& Portals() { return portals_; }
    native_scene_visibility::Hom& HOM() { return hom_; }
    const xr_vector<IRender_Visual*>& Visuals() const { return visuals_; }
    IRender_Visual* Visual(u32 id) const;
    u32 LargestSector() const { return largest_sector_; }
    const std::vector<native_model::MaterialName>& Materials() const;
    const std::shared_ptr<const native_model::GeometryBank>& NormalGeometry() const { return normal_; }
    const std::shared_ptr<const native_model::GeometryBank>& FastGeometry() const { return alternative_; }
private:
    INativeLevelServices& services_;
    NativeModelPool models_;
    native_scene_visibility::Hom hom_;
    native_scene_visibility::PortalScene portals_;
    std::shared_ptr<const native_model::GeometryBank> normal_, alternative_;
    std::shared_ptr<native_model::LevelData> data_;
    xr_vector<IRender_Visual*> visuals_;
    u32 largest_sector_ = UINT32_MAX;
    bool geometry_ready_ = false, materials_ready_ = false;
};
