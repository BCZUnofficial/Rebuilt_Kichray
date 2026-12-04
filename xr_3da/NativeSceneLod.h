#pragma once
#include "NativeSceneTraversal.h"
#include "NativeModelData.h"
#include <algorithm>
#include <utility>
#include <vector>

namespace native_scene
{
// Literal SoC FLOD::_hw. Colors are packed D3DCOLOR words, not RGBA bytes.
struct LodVertexGPU
{
    Vec3 p0,p1,n0,n1;
    std::uint32_t sun_af;
    float t0[2],t1[2];
    std::uint32_t rgbh0,rgbh1;
};
static_assert(sizeof(LodVertexGPU)==76,"source FLOD vertex stride");
static_assert(offsetof(LodVertexGPU,sun_af)==48,"source FLOD packed alpha");
static_assert(offsetof(LodVertexGPU,t0)==52 && offsetof(LodVertexGPU,t1)==60,"source FLOD UVs");
static_assert(offsetof(LodVertexGPU,rgbh0)==68 && offsetof(LodVertexGPU,rgbh1)==72,"source FLOD lighting");
struct LodView {Sphere sphere;const native_model::LodFacet* facets;};

// Queue records have visual, distance_squared and ssa, in insertion order.
// Host: ReadLod, Element, LockVertices, UnlockVertices, WorldIdentity,
// BindElement, BindGeometry, Draw, AddLodVertices, ClearLods, Floor.
// Floor is the unchanged xrCore iFloor, including its source integer behavior.
// No callback reads or owns a D3D9 resource. BindGeometry receives the first
// visual identity; native owners use the common 76-byte stream and quad IB.
class LodRenderer
{
    static const std::size_t NoNode=std::size_t(-1);
    struct Node {std::size_t item,left,right;};
    std::vector<Node> tree_;
    std::vector<std::size_t> ordered_;
    std::vector<std::uint32_t> groups_;
    void Visit(std::size_t index,bool reverse)
    {
        if(index==NoNode)return;
        const Node& n=tree_[index];
        Visit(reverse?n.right:n.left,reverse);
        ordered_.push_back(n.item);
        Visit(reverse?n.left:n.right,reverse);
    }
    template<class Queue>void Order(const Queue& queue,bool reverse)
    {
        tree_.clear();ordered_.clear();
        for(std::size_t i=0;i<queue.size();++i)
        {
            if(tree_.empty()){tree_.push_back({i,NoNode,NoNode});continue;}
            std::size_t p=0;
            for(;;)
            {
                // FixedMAP::insertInAnyWay: equal keys go left, NaN right.
                const bool left=queue[i].distance_squared<=queue[tree_[p].item].distance_squared;
                const std::size_t next=left?tree_[p].left:tree_[p].right;
                if(next!=NoNode){p=next;continue;}
                const std::size_t n=tree_.size();tree_.push_back({i,NoNode,NoNode});
                if(left)tree_[p].left=n;else tree_[p].right=n;
                break;
            }
        }
        if(!tree_.empty())Visit(0,reverse);
    }
    static std::uint32_t Byte(int x){return std::uint32_t(x<0?0:(x>255?255:x));}
    static Vec3 Add(const native_model::Float3& a,const Vec3& b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
    static Vec3 Vector(const native_model::Float3& v){return {v.x,v.y,v.z};}
public:
    template<class Queue,class Host>void Render(const Queue& queue,Host& host,
        const Vec3& camera,float lod_a,float lod_b,bool setup_zb,bool clear)
    {
        Order(queue,!setup_zb);
        if(ordered_.empty())return;
        // Shader.h: SE_R1_LMODELS=4; this is not SE_R2_SHADOW (2).
        const std::uint32_t slot=setup_zb?4u:1u;
        const VisualId first=queue[ordered_[0]].visual;
        auto current_element=host.Element(first,slot);
        std::uint32_t current_count=0,offset=0;
        LodVertexGPU* output=host.LockVertices(std::uint32_t(ordered_.size()*4),sizeof(LodVertexGPU),offset);
        float range=lod_a-lod_b;if(range<0.0000001f)range=0.0000001f;
        for(std::size_t i=0;i<ordered_.size();++i)
        {
            const auto& item=queue[ordered_[i]];
            if(host.Element(item.visual,slot)==current_element)++current_count;
            else{groups_.push_back(current_count);current_element=host.Element(item.visual,slot);current_count=1;}
            const float difference=item.ssa-lod_b;
            const float scale=difference/range;
            const std::uint32_t alpha=Byte(host.Floor((1-scale)*255.f));
            const LodView view=host.ReadLod(item.visual);
            Vec3 direction={view.sphere.center.x-camera.x,view.sphere.center.y-camera.y,view.sphere.center.z-camera.z};
            const float magnitude=std::sqrt(1.f/(direction.x*direction.x+direction.y*direction.y+direction.z*direction.z));
            direction.x*=magnitude;direction.y*=magnitude;direction.z*=magnitude;
            const float shift_scale=-.5f*view.sphere.radius;
            const Vec3 shift={direction.x*shift_scale,direction.y*shift_scale,direction.z*shift_scale};
            std::pair<float,std::uint32_t> selector[8];
            for(std::uint32_t s=0;s<8;++s)
            {
                const auto& n=view.facets[s].normal;
                selector[s]={direction.x*n.x+direction.y*n.y+direction.z*n.z,s};
            }
            std::sort(selector,selector+8,[](const std::pair<float,std::uint32_t>& a,const std::pair<float,std::uint32_t>& b){return a.first<b.first;});
            const float a=selector[7].first,b=selector[6].first,c=selector[5].first;
            const float factor=.5f+.5f*(1-(b-c)/(a-c));
            const std::uint32_t blend=Byte(host.Floor(factor*255.5f));
            const auto& best=view.facets[selector[7].second];
            const auto& next=view.facets[selector[6].second];
            static const int vertex_order[4]={3,0,2,1};
            for(unsigned v=0;v<4;++v)
            {
                const unsigned id=vertex_order[v];
                output->p0=Add(next.vertices[id].position,shift);output->p1=Add(best.vertices[id].position,shift);
                output->n0=Vector(next.normal);output->n1=Vector(best.normal);
                output->sun_af=(blend<<24)|(std::uint32_t(next.vertices[id].sun)<<16)|(std::uint32_t(best.vertices[id].sun)<<8)|alpha;
                output->t0[0]=next.vertices[id].uv[0];output->t0[1]=next.vertices[id].uv[1];
                output->t1[0]=best.vertices[id].uv[0];output->t1[1]=best.vertices[id].uv[1];
                output->rgbh0=next.vertices[id].rgb_hemi;output->rgbh1=best.vertices[id].rgb_hemi;++output;
            }
        }
        groups_.push_back(current_count);
        host.UnlockVertices(std::uint32_t(ordered_.size()*4),sizeof(LodVertexGPU));
        std::size_t current=0;host.WorldIdentity();
        for(std::size_t g=0;g<groups_.size();++g)
        {
            const std::uint32_t count=groups_[g];
            host.BindElement(host.Element(queue[ordered_[current]].visual,slot));
            host.BindGeometry(first);
            host.Draw(offset,4*count,2*count);host.AddLodVertices(4*count);
            current+=count;offset+=4*count;
        }
        ordered_.clear();groups_.clear();
        if(clear)host.ClearLods();
    }
};
}
