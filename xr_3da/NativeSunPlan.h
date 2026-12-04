#pragma once
#include "NativeSceneTraversal.h"
#include <vector>

// Public native-owned POD math boundary. The implementation uses the engine's
// source Fvector/Fmatrix and D3DX CPU mathematics only, never HW/RCache/R2.
namespace native_sun
{
using native_scene::Vec3;using native_scene::Matrix;using native_scene::Box;
struct Plane {Vec3 normal;float distance;};
enum class Cascade { Near, Far, Middle };
struct Input
{
    Matrix view;
    Vec3 camera,sun_position,sun_direction;
    float fov,aspect,environment_far,near_distance,near_border,tsm_projection;
    std::uint32_t map_size;
    bool tsm,focus;
    std::uint32_t sector = UINT32_MAX;
};
struct Plan
{
    Matrix projection,full,inverse,cull,combine;
    Vec3 cull_cop;
    std::vector<Plane> planes;
    std::uint32_t sector=UINT32_MAX;
    // Source X.D minX,minY,maxX,maxY. This is the near partial-depth-clear
    // rectangle, not permission to add a raster scissor to all shadow draws.
    std::int32_t min_x=0,min_y=0,max_x=0,max_y=0;
};
void BuildPreliminary(const Input&,Cascade,Plan&);
// Linear depths along the eye direction. Equal endpoints select a hard split.
struct SurfaceSplit { float begin,end; };
SurfaceSplit SurfaceBlendRange(float near_distance,float environment_far);
SurfaceSplit SurfaceMiddleBlendRange(float near_distance,float environment_far);
// One history per independently rasterized grid. XY stores world-to-shadow axes in texels
// and the subtexel origin carried between consecutive light orientations.
struct SurfaceGrid
{
    struct Axis
    {
        Vec3 basis{};
        double phase = 0;
        bool valid = false;
        double AdvancePhase(const Vec3& nextBasis, const Vec3& anchor);
    };
    Axis x,y;
};
void BuildSurface(const Input&,Cascade,SurfaceSplit,Plan&,SurfaceSplit middle={},SurfaceGrid* grid=nullptr);
void FinalizeFar(const Input&,const native_scene::Span<Box>& casters,
    const native_scene::Span<Box>& receivers,Plan&);
// Largest sector uses source float box.getvolume and strict > from initial0.
std::uint32_t LargestSector(native_scene::Span<Box> sectors);
}
