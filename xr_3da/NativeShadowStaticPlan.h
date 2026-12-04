#pragma once
#include "Frustum.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

// Worker input is a read-only level snapshot. Actions run on the render thread
// at the original traversal position of the light's starting sector.
namespace native_shadow_static
{
enum Kind { Fallback, Hierarchy, Leaf, Lod };
struct Node
{
    Fvector center;
    float radius;
    Fbox box;
    std::uint32_t child_begin,child_count;
    Kind kind;
};
struct Input
{
    const Node* nodes;
    std::size_t node_count;
    const std::uint32_t* children;
    std::size_t child_count;
    std::uint32_t root,subtree_size;
};
enum Operation { Insert, Leaves, Test };
struct Action {std::uint32_t id,planes;Operation operation;};
struct Plan
{
    static constexpr std::size_t Capacity=512;
    Action actions[Capacity];
    std::uint32_t count=0,visited=0,root=0xffffffffu;
    bool complete=false;
    CFrustum frustum;
};

inline bool Append(Plan& out,std::uint32_t id,std::uint32_t planes,Operation operation)
{
    if(out.count==Plan::Capacity)return false;
    out.actions[out.count++]={id,planes,operation};
    return true;
}
inline bool Visit(const Input& in,Plan& out,std::uint32_t id,std::uint32_t planes,unsigned depth)
{
    if(id>=in.node_count||depth>96)return false;
    ++out.visited;
    const Node& node=in.nodes[id];
    if(node.kind==Fallback)return Append(out,id,planes,planes?Test:Leaves);
    if(planes){
        // The frustum API takes a non-const center. Keep the shared bounds immutable.
        Fvector center=node.center;
        if(out.frustum.testSAABB(center,node.radius,node.box.data(),planes)==fcvNone)return true;
    }
    if(node.kind==Leaf)return Append(out,id,0,Insert);
    if(node.kind==Lod)return Append(out,id,0,Leaves);
    if(node.child_begin>in.child_count||node.child_count>in.child_count-node.child_begin)return false;
    for(std::uint32_t i=0;i<node.child_count;++i)
        if(!Visit(in,out,in.children[node.child_begin+i],planes,depth+1))return false;
    return true;
}
inline void Build(const Input& in,const CFrustum& frustum,Plan& out)
{
    out.count=0;out.visited=0;out.root=in.root;out.complete=false;
    if(frustum.p_count<=0||frustum.p_count>FRUSTUM_MAXPLANES)return;
    out.frustum.p_count=frustum.p_count;
    std::memcpy(out.frustum.planes,frustum.planes,sizeof(frustum.planes[0])*frustum.p_count);
    out.complete=Visit(in,out,in.root,frustum.getMask(),0);
    if(!out.complete)out.count=0;
}
inline bool Matches(const Plan& plan,const CFrustum& frustum,std::uint32_t root)
{
    return plan.complete && plan.root==root && plan.frustum.p_count==frustum.p_count &&
        std::memcmp(plan.frustum.planes,frustum.planes,sizeof(frustum.planes[0])*frustum.p_count)==0;
}
template<class Traversal,class Host>
void Replay(const Plan& plan,Traversal& traversal,Host& host)
{
    for(std::uint32_t i=0;i<plan.count;++i){
        const auto& action=plan.actions[i];
        switch(action.operation){
        case Insert:host.InsertStatic(action.id);break;
        case Leaves:traversal.AddLeavesStatic(action.id);break;
        case Test:traversal.AddStatic(action.id,action.planes);break;
        }
    }
}
}
