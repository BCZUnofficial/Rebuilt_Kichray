#pragma once
#include "NativeWorldMaterial.h"

class NativeWorldMaterialScripts
{
public:
    NativeWorldMaterialScripts();
    ~NativeWorldMaterialScripts();
    bool Load(std::string& error);
    void Unload();
    bool Has(const char* shader) const;
    bool Compile(const char* shader,const std::vector<std::string>& textures,
                 const native_world_material::TextureLookup&,
                 native_world_material::Material&,std::string& error) const;
private:
    NativeWorldMaterialScripts(const NativeWorldMaterialScripts&)=delete;
    NativeWorldMaterialScripts& operator=(const NativeWorldMaterialScripts&)=delete;
    struct Impl;
    Impl* impl_;
};
