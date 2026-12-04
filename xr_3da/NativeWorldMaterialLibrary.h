#pragma once
#include "NativeWorldMaterial.h"
#include <map>

// Native CPU ownership of source shaders.xr and texture metadata. It does not
// construct a legacy resource manager, a D3D9 shader, or a graphics device.
class NativeWorldMaterialLibrary : public native_world_material::TextureLookup
{
public:
    NativeWorldMaterialLibrary();
    ~NativeWorldMaterialLibrary();
    bool Load(std::string& error);
    void Unload();
    native_world_material::TextureInfo Describe(const std::string&) const override;
    bool Compile(const char* shader,const char* textures,const native_world_material::Options&,
                 native_world_material::Material&,std::string& error) const;
    bool HasScript(const char* shader) const;
    std::size_t TextureDescriptionCount() const;
    std::size_t BlenderCount() const;
private:
    NativeWorldMaterialLibrary(const NativeWorldMaterialLibrary&)=delete;
    NativeWorldMaterialLibrary& operator=(const NativeWorldMaterialLibrary&)=delete;
    struct Impl;
    Impl* impl_;
};
