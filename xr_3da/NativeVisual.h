#pragma once
#include "NativeModelData.h"
#include "FBasicVisual.h"

class NativeModelPool;
class CKinematics;
struct NativeModelSkinCache
{
    u32 discard_id = 0, vertex_count = 0, vertex_offset = 0;
};
struct NativeModelDrawRange
{
    const native_model::Mesh* mesh;
    u32 first_vertex, vertex_count, first_index, index_count;
    bool fast_path;
};
class INativeModelRender
{
public:
    virtual ~INativeModelRender() = default;
    virtual bool ShadowPhase() const = 0;
    virtual void Draw(IRender_Visual&, const native_model::VisualData&,
        const NativeModelDrawRange&, CKinematics* skeleton) = 0;
    virtual void DrawLOD(IRender_Visual&, const native_model::VisualData&, float lod) = 0;
    // Address removal only; the derived visual's destructor may already have run.
    virtual void ForgetVisual(IRender_Visual*) {}
};

// Per-instance ownership is independent from the legacy shader/mesh fields.
// The inherited ref_shader remains empty; materials belong to the native host.
class NativeVisualOwner
{
public:
    explicit NativeVisualOwner(NativeModelPool& pool) : pool_(pool) {}
    virtual ~NativeVisualOwner();
    const native_model::VisualData& Data() const;
    std::shared_ptr<const native_model::VisualData> SharedData() const { return data_; }
    virtual CKinematics* SkeletonParent() const { return nullptr; }
    NativeModelSkinCache& SoftwareSkinCache() { return skin_cache_; }
protected:
    void LoadData(IRender_Visual&, const char*, IReader*, u32);
    void CopyData(IRender_Visual& destination, IRender_Visual* source);
    void ReleaseData() { data_.reset(); }
    void DrawMesh(IRender_Visual&, float lod, int& last_lod, CKinematics* parent = nullptr);
    NativeModelPool& pool_;
    std::shared_ptr<const native_model::VisualData> data_;
    IRender_Visual* self_ = nullptr;
    NativeModelSkinCache skin_cache_;
};
NativeVisualOwner* NativeVisualData(IRender_Visual*);
const NativeVisualOwner* NativeVisualData(const IRender_Visual*);
IRender_Visual* CreateNativeVisual(NativeModelPool&, u32 type);
