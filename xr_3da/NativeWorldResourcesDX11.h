#pragma once
#include "NativeModelData.h"
#include "NativeWorldMaterial.h"
#include "NativeWorldGeometryDX11.h"
#include "NativeWorldMaterialSet.h"

class NativeRenderResourcesDX11;
struct NativeWorldSurfaceDX11;
struct NativeWorldMeshBindingDX11
{
    NativeWorldVertexBufferDX11* vertices=nullptr;
    NativeWorldIndexBufferDX11* indices=nullptr;
};

// Scene-owned GPU cache. CPU model data keeps source banks shared; this owner
// independently uploads them and interns material bindings before scene submit.
class NativeWorldResourcesDX11
{
public:
    NativeWorldResourcesDX11(NativeWorldGeometryDX11&,NativeRenderResourcesDX11&);
    ~NativeWorldResourcesDX11();
    void SetHardwareShadow(bool);
    bool Mesh(const native_model::Mesh&,NativeWorldMeshBindingDX11&,std::string& error);
    bool Indices(const std::shared_ptr<const native_model::IndexBuffer>&,
        NativeWorldIndexBufferDX11*&,std::string& error);
    // Canonical CPU pass owns source ordering/state/texture resolution. Its
    // material registry and retained textures must outlive this GPU cache.
    bool Surface(const NativeWorldMaterialSet::PassRecord&,
        const native_model::VertexBuffer&,NativeWorldVertexBufferDX11&,
        const NativeWorldSurfaceDX11*&,std::string& error);
    NativeWorldProgramDX11* Program(const NativeWorldSurfaceDX11&) const;
    NativeWorldTexturesDX11 Textures(const NativeWorldSurfaceDX11&,std::uint32_t time) const;
    // Run after model deletion has released CPU owners, outside scene submit.
    void CollectUnusedMeshes();
    void Clear();
    void ForgetMaterialOwner(std::uint64_t);
private:
    NativeWorldResourcesDX11(const NativeWorldResourcesDX11&)=delete;
    NativeWorldResourcesDX11& operator=(const NativeWorldResourcesDX11&)=delete;
    struct Impl;
    Impl* impl_;
};
