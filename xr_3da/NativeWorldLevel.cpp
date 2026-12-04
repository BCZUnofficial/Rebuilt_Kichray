#include "stdafx.h"
#include "NativeWorldLevel.h"
#include "NativeSunPlan.h"
#include "xrLevel.h"

namespace
{
native_model::Bytes ReaderBytes(IReader& reader)
{
    reader.rewind();
    return {static_cast<const std::uint8_t*>(reader.pointer()),static_cast<std::size_t>(reader.length())};
}
std::shared_ptr<const native_model::GeometryBank> LoadBank(const char* filename, const native_model::DecodeOptions& options)
{
    IReader* reader=FS.r_open("$level$",filename);R_ASSERT2(reader,filename);
    auto bank=std::make_shared<native_model::GeometryBank>();std::string error;
    const bool valid=native_model::DecodeGeometry(ReaderBytes(*reader),*bank,error,options);
    FS.r_close(reader);R_ASSERT2(valid,error.c_str());return bank;
}
}
NativeWorldLevel::NativeWorldLevel(INativeModelRender& render,
    native_scene_visibility::VisibilityHost& visibility, INativeLevelServices& services)
    :services_(services),models_(render),hom_(visibility)
{
    models_.SetLevelVisuals(&visuals_);
}
NativeWorldLevel::~NativeWorldLevel() { UnloadGeometry(); }
IRender_Visual* NativeWorldLevel::Visual(u32 id) const
{R_ASSERT(id<visuals_.size());return visuals_[id];}
const std::vector<native_model::MaterialName>& NativeWorldLevel::Materials() const
{R_ASSERT(data_);return data_->materials;}
void NativeWorldLevel::LoadGeometry(IReader& level,const CDB::MODEL* collision,const CDB::TRI* triangles,bool dedicated)
{
    R_ASSERT(!geometry_ready_ && !data_);
    services_.BeginLoad();
    data_=std::make_shared<native_model::LevelData>();
    const auto bytes=ReaderBytes(level);const auto options=models_.DecodingOptions();std::string error;
    services_.LoadTitle("st_loading_shaders");
    const bool materials_valid=native_model::DecodeLevelMaterials(bytes,data_->materials,error,options);
    R_ASSERT2(materials_valid,error.c_str());
    services_.LoadLevelMaterials(data_->materials);materials_ready_=true;

    services_.CreateLevelComponents();
    if(!dedicated)
    {
        services_.LoadTitle("st_loading_geometry");
        normal_=LoadBank("level.geom",options);
        alternative_=LoadBank("level.geomx",options);
        models_.SetGeometry(normal_,alternative_);
        native_model::LevelData decoded;
        const bool visuals_valid=native_model::DecodeLevel(bytes,*normal_,*alternative_,decoded,error,options);
        R_ASSERT2(visuals_valid,error.c_str());
        data_->visuals=std::move(decoded.visuals);

        services_.LoadTitle("st_loading_spatial_db");
        IReader* visual_chunks=level.open_chunk(fsL_VISUALS);R_ASSERT(visual_chunks);
        visuals_.reserve(data_->visuals.size());
        for(u32 id=0;id<data_->visuals.size();++id)
        {
            IReader* reader=visual_chunks->open_chunk(id);R_ASSERT(reader);
            std::shared_ptr<const native_model::VisualData> alias(data_,&data_->visuals[id]);
            // Source level IDs become visible after each Load; hierarchy links
            // see precisely the previously inserted source visual prefix.
            visuals_.push_back(models_.LoadDecoded(nullptr,reader,std::move(alias)));
            reader->close();
        }
        visual_chunks->close();
        services_.LoadTitle("st_loading_details");services_.LoadLevelDetails();
    }
    services_.LoadTitle("st_loading_sectors_portals");
    portals_.Load(&level,collision,triangles,dedicated);
    if(!dedicated)
    {
        std::vector<native_scene::Box> sector_bounds;
        sector_bounds.reserve(portals_.Sectors.size());
        for(const auto* sector : portals_.Sectors)
        {
            const Fbox& box = Visual(sector->visual)->vis.box;
            sector_bounds.push_back({{box.min.x,box.min.y,box.min.z},{box.max.x,box.max.y,box.max.z}});
        }
        largest_sector_ = native_sun::LargestSector({sector_bounds.data(),sector_bounds.size()});
    }
    hom_.Load();
    services_.LoadLevelLights(level);
    // Host graph queues must be clear
    // at this load boundary, just like the source lstLODs/mapLOD reset.
    services_.EndLoad();geometry_ready_=true;
}
void NativeWorldLevel::UnloadGeometry()
{
    if(!data_)return;
    hom_.Unload();
    services_.UnloadLevelDetails();
    portals_.Unload();
    largest_sector_ = UINT32_MAX;
    services_.UnloadLevelLights();
    for(u32 i=0;i<visuals_.size();++i){visuals_[i]->Release();xr_delete(visuals_[i]);}
    visuals_.clear();
    models_.SetGeometry(nullptr,nullptr);
    normal_.reset();alternative_.reset();
    services_.DestroyLevelComponents();
    // Aliasing SharedData references can outlive the level owner (a copied
    // visual retains its source mesh). Do not clear their backing vector.
    if(materials_ready_){services_.UnloadLevelMaterials();materials_ready_=false;}
    data_.reset();geometry_ready_=false;
}
