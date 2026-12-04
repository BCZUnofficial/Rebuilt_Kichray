#pragma once
#include "NativeSceneTraversal.h"
class CFrustum;

namespace native_lighting
{
using native_scene::Matrix;using native_scene::Vec3;using native_scene::Sphere;
struct Constants
{
    // Source shader rows, not raw Fmatrix memory. GPU owner has the same POD
    // fields; integration must assert size/offsets before copying this block.
    float world_view_projection[16],texgen[16],texgen_jitter[16];
    float shadow[16],sunmask[12],lightmap[8];
    float light_position[4],light_direction[4],light_color[4],material[4];
};
struct DepthBounds {bool enabled;float minimum,maximum;};
struct PacketFrame
{
    Matrix view,projection,full;
    Vec3 camera,camera_direction;
    std::uint32_t width,height,shadow_size;
    float gloss_factor,material[4];
    float sun_near,near_scale,near_bias,far_scale,far_bias,tsm_bias;
    float local_scale,local_bias,wind_direction,time_delta;
    bool hardware_shadow,sun_filter,depth_bounds_supported,depth_bounds_enabled;
    float sun_blend_begin=0, sun_blend_end=0; // Zero/zero selects legacy. Equal positive edges retain a stable Near kernel.
    float sun_middle_end=0; // Last receiver eye depth covered by the Middle map.
};
enum class SunPhase {Near,Far,Luminance,Middle};
struct SunInput {Matrix combine;Vec3 direction,color;};
struct SunState
{
    // Retain the source cloud speed across levels; overlapped phases sample the same instant.
    float cloud_shift=0;
};
struct SunPacket {Constants constants;float mask_direction[4],clip_depth;DepthBounds depth_bounds;};
enum class LightVolume {Point,Spot,OmniPart,Reflected};
enum class LightElement {Unshadowed,Normal,FullSize,Translucent};
struct LocalInput
{
    Matrix world,shadow_view,shadow_projection;
    Vec3 position,direction,color;
    Sphere spatial;
    float range,lod;
    std::uint32_t tile_size,tile_x,tile_y;
    LightVolume volume;
    bool shadow,translucent;
    // Exact source ViewBase.testSphere(spatial, R*1.01) == fcvFully, supplied
    // only when source NVDBT capability+setting are enabled. No extra culling.
    bool source_sphere_fully_visible;
};
struct LocalPacket {Constants constants;DepthBounds depth_bounds;LightVolume volume;LightElement element;bool near_intersect;};
void BuildSunPacket(const PacketFrame&,const SunInput&,SunPhase,SunState&,SunPacket&);
void BuildVolumeShadowMatrix(const Matrix& view,const Matrix& combine,std::uint32_t map_size,
    float depth_scale,float depth_bias,float shader_rows[16]);
void BuildLocalPacket(const PacketFrame&,const LocalInput&,LocalPacket&);
// Query volumes need only the same source model-view-projection matrix. This
// avoids reading shadow tiles/LOD/material or advancing cloud state for queries.
void BuildVolumeMatrix(const PacketFrame&,const Matrix& world,float shader_rows[16]);
// Use the actual persistent source ViewBase; no per-light frustum reconstruction.
bool SourceDepthBoundsEligible(const CFrustum&,const Sphere&);
}
