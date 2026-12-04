#pragma once
#include "NativeWorldGeometryDX11.h"
#include "NativeWorldMaterialSet.h"
#include <cstddef>
#include <cstdint>

struct NativeWorldDetailMaterialDX11;
class NativeWorldDetailsDX11
{
public:
    struct Model
    {
        // Source fvfVertexIn: float3 position, float u,v, exactly 20 bytes.
        const void* vertices=nullptr;
        const std::uint16_t* indices=nullptr;
        std::uint32_t vertex_count=0,index_count=0;
        float minimum_y=0,maximum_y=0;
        NativeWorldDetailMaterialDX11* material=nullptr;
    };
    struct Target
    {
        ID3D11RenderTargetView* colors[4]={};
        ID3D11DepthStencilView* depth=nullptr;
        std::uint32_t target_width=0,target_height=0;
        std::uint32_t x=0,y=0,width=0,height=0;
        bool shadow=false;
        std::uint32_t color_write_mask=15;
        bool near_sun_pcf_bias=false;
    };
    struct Frame
    {
        NativeWorldConstantsDX11 constants={}; // source identity world/current view+projection
        Target target;
        std::uint32_t continual_time=0,anisotropy=1;
        float mip_bias=0;
    };
    struct alignas(16) Batch
    {
        float consts[4]={},wave[4]={},direction[4]={};
    };
    struct Instance
    {
        float rows[3][4];
        float sun,hemi;
    };
    static_assert(sizeof(Instance)==56 && offsetof(Instance,sun)==48,"Details instance stream ABI");
    struct Statistics
    {
        std::uint64_t draws=0,vertices=0,triangles=0,instances=0;
        std::uint64_t shader_compiles=0,constant_uploads=0;
        std::uint64_t instance_uploads=0,instance_bytes_uploaded=0;
        std::uint64_t model_vertex_bytes=0,model_index_bytes=0,instance_buffer_bytes=0;
    };
    NativeWorldDetailsDX11(NativeDeviceDX11&,NativeRenderResourcesDX11&,NativeWorldGeometryDX11&);
    ~NativeWorldDetailsDX11();
    HRESULT CreateMaterial(const NativeWorldMaterialSet::PassRecord& wave,
        const NativeWorldMaterialSet::PassRecord& still,NativeWorldDetailMaterialDX11*&);
    void DestroyMaterial(NativeWorldDetailMaterialDX11*&);
    // Floor is the source engine iFloor, not a mathematically substituted floor.
    HRESULT LoadModels(const Model*,std::uint32_t count,int(*floor)(float));
    void UnloadModels();
    HRESULT Begin(const Frame&);
    HRESULT UploadInstances(const Instance* instances,std::uint32_t count);
    HRESULT SetMaterial(const float (&material)[4]);
    struct MeshCounts { std::uint32_t vertices,triangles; };
    MeshCounts FarModel(std::uint32_t model) const;
    HRESULT Draw(std::uint32_t model,std::uint32_t element,std::uint32_t first,std::uint32_t count,const Batch&,bool far_lod=false);
    HRESULT End(); // source post-Details CullCCW; invalidate world/UI binding caches
    void Destroy();
    Statistics ReadStatistics() const;
    const char* LastDiagnostic() const;
private:
    NativeWorldDetailsDX11(const NativeWorldDetailsDX11&)=delete;
    NativeWorldDetailsDX11& operator=(const NativeWorldDetailsDX11&)=delete;
    struct Impl;Impl* impl_;
};
