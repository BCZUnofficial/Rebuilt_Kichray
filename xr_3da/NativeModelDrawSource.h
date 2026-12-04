#pragma once
#include "NativeVisual.h"
#include "NativeWorldGeometryDX11.h"

struct vertRender;
// Native vertex-ring ownership is external. Lock can change DiscardId, just
// like the source stream; the cache records the post-Lock epoch and offset.
class INativeModelSkinStream
{
public:
    virtual ~INativeModelSkinStream() = default;
    virtual u32 DiscardId() const = 0;
    virtual vertRender* Lock(u32 vertex_count, u32 stride, u32& vertex_offset) = 0;
    virtual void Unlock(u32 vertex_count, u32 stride) = 0;
};
struct NativeTreeFrameInput
{
    u32 frame;
    float time_global, wind_rotation, wind_amplitude, wind_speed, brightness;
    Fvector wave;
};
// One per native renderer, matching the function-static SoC tree frame cache.
class NativeTreeFrameCache
{
public:
    void Apply(const NativeTreeFrameInput&, const native_model::TreeData&,
               const Fmatrix& view, NativeWorldConstantsDX11&);
private:
    u32 frame_ = 0;
    float scale_ = 0;
    Fvector4 wave_ = {0,0,0,0}, wind_ = {0,0,0,0};
};

// All engine matrices are converted from Fmatrix storage to shader row arrays.
// Globals/environment/detail/material fields are preserved for their owner.
void NativeModelMatrices(const Fmatrix& world, const Fmatrix& view,
                         const Fmatrix& projection, NativeWorldConstantsDX11&);
// RM_SINGLE changes world once; other skin modes retain the submitted world.
void NativeModelSkinWorld(const native_model::SkinData&, CKinematics&,
                          const Fmatrix& submitted_world, Fmatrix& result);
// Writes 3 rows per source index [0,bone_count), including unused indices.
u32 NativeModelBoneRows(const native_model::SkinData&, CKinematics&,
                        float* destination, u32 capacity_rows);
// Literal source cache predicate: equal vertex counts re-skin; smaller counts
// can reuse the previous stream slice until its discard epoch changes.
u32 NativeModelSoftwareSkin(const native_model::SkinData&, CKinematics&, u32 vertex_count,
                           NativeModelSkinCache&, INativeModelSkinStream&);
