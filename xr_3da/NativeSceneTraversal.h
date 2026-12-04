#pragma once

// Independent CPU traversal. Behavioral donor: SoC r__dsgraph_build.cpp.
// No legacy renderer, graphics resource, GPU command, or per-frame capture dependency.
#include <cstddef>
#include <cstdint>
#include <cmath>

namespace native_scene
{
typedef std::uint32_t VisualId;
static const VisualId NoVisual = UINT32_MAX;

struct Vec3 { float x, y, z; };
struct Matrix { float m[16]; };
struct Sphere { Vec3 center; float radius; };
struct Box { Vec3 minimum, maximum; };
template<class T> struct Span { const T* data; std::size_t size; };
enum Visibility { None = 0, Partial = 1, Full = 2 };
enum VisualKind
{
    Normal = 0, Hierarchy = 1, Progressive = 2, SkeletonAnimated = 3,
    SkeletonProgressive = 4, SkeletonStatic = 5, Lod = 6, TreeStatic = 7,
    ParticleEffect = 8, ParticleGroup = 9, SkeletonRigid = 10, TreeProgressive = 11
};
struct ParticleItem
{
    VisualId effect;
    Span<VisualId> related, free;
};
struct VisualView
{
    std::uint32_t kind;
    Sphere sphere;
    Box box;
    Span<VisualId> children;
    Span<ParticleItem> particles;
    VisualId skeleton_lod;
    float lod_factor;
};
struct Thresholds
{
    float discard, lod_a, lod_b, glod_start, glod_end, detail_range;
};
struct CameraSettings
{
    std::uint32_t width,height;
    float fov,lod,ssa_discard,ssa_dont_sort,ssa_lod_a,ssa_lod_b,
        glod_ssa_start,glod_ssa_end,ssa_hzb_vs_textures,detail_parallax_range;
};
struct CameraThresholds
{
    Thresholds visuals;
    float screen,dont_sort,hzb_vs_textures;
};
inline float Square(float value){return value*value;}
inline CameraThresholds CalculateThresholds(const CameraSettings& s)
{
    CameraThresholds t;
    const float fov_factor=Square(90.f/s.fov);
    t.screen=float(s.width*s.height)*fov_factor*(0.0000001f+s.lod);
    t.visuals.discard=Square(s.ssa_discard)/t.screen;
    t.dont_sort=Square(s.ssa_dont_sort/3)/t.screen;
    t.visuals.lod_a=Square(s.ssa_lod_a/3)/t.screen;
    t.visuals.lod_b=Square(s.ssa_lod_b/3)/t.screen;
    t.visuals.glod_start=Square(s.glod_ssa_start/3)/t.screen;
    t.visuals.glod_end=Square(s.glod_ssa_end/3)/t.screen;
    t.hzb_vs_textures=Square(s.ssa_hzb_vs_textures/3)/t.screen;
    t.visuals.detail_range=s.detail_parallax_range*t.screen/(1024.f*768.f);
    return t;
}

inline Vec3 TransformTiny(const Matrix& m, const Vec3& p)
{
    const Vec3 r = {
        p.x*m.m[0] + p.y*m.m[4] + p.z*m.m[8] + m.m[12],
        p.x*m.m[1] + p.y*m.m[5] + p.z*m.m[9] + m.m[13],
        p.x*m.m[2] + p.y*m.m[6] + p.z*m.m[10] + m.m[14]
    };
    return r;
}
inline float CalcSSA(float& distance_squared, const Vec3& camera, const Vec3& center, float radius)
{
    distance_squared = (camera.x-center.x)*(camera.x-center.x)
        + (camera.y-center.y)*(camera.y-center.y)
        + (camera.z-center.z)*(camera.z-center.z) + 0.0000100f;
    return radius/distance_squared;
}
inline float GeometryLOD(float source_key, const Thresholds& t)
{
    float q = (source_key-t.glod_end)/(t.glod_start-t.glod_end);
    // Literal clampr order, including NaN behavior. Strict queues pass distance,
    // ordinary queues pass SSA: the donor's sorted_L1 intentionally differs.
    q = q < 0.f ? 0.f : (q > 1.f ? 1.f : q);
    return std::sqrt(q);
}
inline std::uint32_t SelectElement(bool normal_phase, float distance_squared,
    float radius, float detail_range)
{
    return normal_phase ? ((std::sqrt(distance_squared)-radius)<detail_range ? 0u : 1u) : 2u;
}

// Host contract (all synchronous, no GPU operations):
// ReadVisual(id) -> VisualView: borrowed ranges live until this traversal returns.
// TestSphere(id, transformed_center, radius, planes&) and TestSAABB(id, planes&)
// implement the selected source frustum and mutate planes just as CFrustum does.
// VisibleHOM(id) owns source vis_data cache, RNG and enable/synchronization state.
// CalculateBones(id, true), CalculateWallmarks(id) retain source side effects.
// InsertStatic/InsertDynamic own markers, SSA/shader routing and graph insertion.
// InsertLOD(id, distance_squared, ssa) inserts into the separate source LOD map.
// The host must not retain the temporary VisualView itself.
template<class Host> class Traversal
{
public:
    Traversal(Host& host, const Vec3& camera, const Matrix& world, const Thresholds& thresholds)
        : host_(host), camera_(camera), world_(world), thresholds_(thresholds) {}

    void AddLeavesDynamic(VisualId id)
    {
        if (id == NoVisual) return;
        const VisualView v = host_.ReadVisual(id);
        switch (v.kind)
        {
        case ParticleGroup: Particles(v.particles, false, 0); return;
        case Hierarchy: Children(v.children, 0, false, false); return;
        case SkeletonAnimated:
        case SkeletonRigid: SkeletonDynamic(id, v); return;
        default: host_.InsertDynamic(id, TransformTiny(world_, v.sphere.center)); return;
        }
    }
    void AddLeavesStatic(VisualId id)
    {
        if (!host_.VisibleHOM(id)) return;
        const VisualView v = host_.ReadVisual(id);
        switch (v.kind)
        {
        case ParticleGroup: Particles(v.particles, false, 0); return;
        case Hierarchy: Children(v.children, 0, true, false); return;
        case SkeletonAnimated:
        case SkeletonRigid:
            host_.CalculateBones(id, true);
            Children(host_.ReadVisual(id).children, 0, true, false);
            return;
        case Lod: StaticLOD(id, v); return;
        default: host_.InsertStatic(id); return;
        }
    }
    bool AddDynamic(VisualId id, std::uint32_t planes)
    {
        const VisualView v = host_.ReadVisual(id);
        const Vec3 center = TransformTiny(world_, v.sphere.center);
        const Visibility visible = host_.TestSphere(id, center, v.sphere.radius, planes);
        if (visible == None) return false;
        switch (v.kind)
        {
        case ParticleGroup: Particles(v.particles, visible == Partial, planes); break;
        case Hierarchy: Children(v.children, planes, false, visible == Partial); break;
        case SkeletonAnimated:
        case SkeletonRigid: SkeletonDynamic(id, v); break;
        default: host_.InsertDynamic(id, center); break;
        }
        return true;
    }
    void AddStatic(VisualId id, std::uint32_t planes)
    {
        const Visibility visible = host_.TestSAABB(id, planes);
        if (visible == None) return;
        if (!host_.VisibleHOM(id)) return;
        const VisualView v = host_.ReadVisual(id);
        switch (v.kind)
        {
        case ParticleGroup: Particles(v.particles, visible == Partial, planes); return;
        case Hierarchy: Children(v.children, planes, true, visible == Partial); return;
        case SkeletonAnimated:
        case SkeletonRigid:
            host_.CalculateBones(id, true);
            Children(host_.ReadVisual(id).children, planes, true, visible == Partial);
            return;
        case Lod: StaticLOD(id, v); return;
        default: host_.InsertStatic(id); return;
        }
    }
private:
    void Children(Span<VisualId> children, std::uint32_t planes, bool is_static, bool test)
    {
        for (std::size_t i=0; i<children.size; ++i)
            if (is_static) { if (test) AddStatic(children.data[i], planes); else AddLeavesStatic(children.data[i]); }
            else { if (test) AddDynamic(children.data[i], planes); else AddLeavesDynamic(children.data[i]); }
    }
    void Particles(Span<ParticleItem> items, bool test, std::uint32_t planes)
    {
        for (std::size_t i=0; i<items.size; ++i)
        {
            const ParticleItem& item = items.data[i];
            if (item.effect != NoVisual)
            {
                if (test) AddDynamic(item.effect, planes); else AddLeavesDynamic(item.effect);
            }
            Children(item.related, planes, false, test);
            Children(item.free, planes, false, test);
        }
    }
    void SkeletonDynamic(VisualId id, const VisualView& v)
    {
        if (v.skeleton_lod != NoVisual)
        {
            float distance;
            const Vec3 center = TransformTiny(world_, v.sphere.center);
            const float ssa = CalcSSA(distance, camera_, center, v.sphere.radius/2.f);
            if (ssa < thresholds_.lod_a) { AddLeavesDynamic(v.skeleton_lod); return; }
        }
        host_.CalculateBones(id, true);
        host_.CalculateWallmarks(id);
        Children(host_.ReadVisual(id).children, 0, false, false);
    }
    void StaticLOD(VisualId id, const VisualView& v)
    {
        float distance;
        float ssa = CalcSSA(distance, camera_, v.sphere.center, v.sphere.radius);
        ssa *= v.lod_factor;
        if (ssa < thresholds_.lod_a)
        {
            if (ssa < thresholds_.discard) return;
            host_.InsertLOD(id, distance, ssa);
        }
        if (ssa > thresholds_.lod_b) Children(v.children, 0, true, false);
    }
    Host& host_;
    const Vec3& camera_;
    const Matrix& world_;
    const Thresholds& thresholds_;
};
}
