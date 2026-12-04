#pragma once
#include "NativeSceneTraversal.h"

namespace native_scene
{
typedef std::uint32_t ElementId;
typedef std::uintptr_t ObjectId;
// These five IDs are separate domains, never native API handles. The resource
// owner interns source-equivalent identities; texture lexicographic ranks live
// in its texture-list metadata, not in a GPU allocation order.
struct GroupIdentity
{
    std::uint64_t vertex_shader, pixel_shader, constants, state, texture_list;
};
struct Element
{
    ElementId id;
    std::uint32_t priority; // original iPriority, normalized only at insertion
    bool strict, distort, emissive, wallmark;
    GroupIdentity group; // first pass, exactly as r__dsgraph_build.cpp
};
enum Queue { Sorted, Hud, Distortion, Emissive, Wallmark };
struct GraphItem
{
    VisualId visual;
    ObjectId object;
    ElementId element;
    Matrix world;
    float ssa, distance_squared;
    // Static strict nodes did not initialize val.ssa in SoC. Consumers must use
    // distance_squared for every sorted queue; this flag makes that explicit.
    bool source_ssa_written;
};
struct GraphContext
{
    Vec3 camera;
    Matrix world;
    ObjectId object;
    std::uint32_t marker;
    bool normal_phase, distortion, hud, invisible, priority_mask[2], capture_wallmarks;
    bool record_bounds, feedback;
    std::uint32_t feedback_breakpoint, static_counter;
    Thresholds thresholds;
};
inline Matrix IdentityMatrix()
{
    const Matrix result={{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    return result;
}

// Host::Marker(id) -> uint32_t& belongs to the native visual instance.
// Host::ReadSphere(id) -> Sphere and Host::GetElement(id,index) -> const Element*.
// There are six source element slots. Missing normal/shadow is an ordinary skip;
// the source assumes special E4 exists for an emissive normal element.
// Append(queue,item), AppendOpaque(dynamic,priority,group,item), FeedbackStatic(id),
// RecordBounds(dynamic,item) are immediate CPU operations. No GPU resource loads.
// Do not reset sorted/HUD maps at BeginFrame: the donor drains each map explicitly.
template<class Host> class GraphInsertion
{
public:
    GraphInsertion(Host& host, GraphContext& context) : host_(host), context_(context) {}
    void InsertStatic(VisualId id) { Insert(id, host_.ReadSphere(id).center, false); }
    void InsertDynamic(VisualId id, const Vec3& center) { Insert(id, center, true); }
private:
    void Insert(VisualId id, const Vec3& center, bool dynamic)
    {
        std::uint32_t& marker = host_.Marker(id);
        if (marker == context_.marker) return;
        marker = context_.marker;
        float distance;
        const float ssa = CalcSSA(distance, context_.camera, center, host_.ReadSphere(id).radius);
        if (ssa <= context_.thresholds.discard) return;
        GraphItem item={id,dynamic?context_.object:ObjectId(0),0,
            dynamic?context_.world:IdentityMatrix(),ssa,distance,true};
        const Element* special=host_.GetElement(id,4);
        if (context_.distortion && special && special->distort && context_.priority_mask[special->priority/2])
        {
            item.element=special->id;
            host_.Append(Distortion,item);
        }
        const std::uint32_t slot=SelectElement(context_.normal_phase,distance,
            host_.ReadSphere(id).radius,context_.thresholds.detail_range);
        const Element* element=host_.GetElement(id,slot);
        if (!element) return;
        const std::uint32_t priority=element->priority/2;
        if (!context_.priority_mask[priority]) return;
        item.element=element->id;
        if (dynamic && context_.hud)
        {
            host_.Append(element->strict?Sorted:Hud,item);
            return;
        }
        if (dynamic && context_.invisible) return;
        if (element->strict)
        {
            item.source_ssa_written=dynamic;
            host_.Append(Sorted,item);
            return;
        }
        if (element->emissive)
        {
            item.element=special->id;
            host_.Append(Emissive,item);
            item.element=element->id;
        }
        if (element->wallmark && context_.capture_wallmarks)
        {
            host_.Append(Wallmark,item);
            return;
        }
        if (!dynamic)
        {
            if (context_.feedback && context_.static_counter==context_.feedback_breakpoint)
                host_.FeedbackStatic(id);
            ++context_.static_counter;
        }
        host_.AppendOpaque(dynamic,priority,element->group,item);
        if (context_.record_bounds) host_.RecordBounds(dynamic,item);
    }
    Host& host_;
    GraphContext& context_;
};
}
