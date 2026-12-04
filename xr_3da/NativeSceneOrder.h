#pragma once
#include "NativeSceneGraph.h"
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace native_scene
{
struct TextureRank
{
    std::uint32_t stage;
    std::uint64_t resource;
    bool operator<(const TextureRank& other) const
    { return stage<other.stage || (stage==other.stage && resource<other.resource); }
    bool operator>(const TextureRank& other) const { return other<*this; }
};
struct NormalItem { float ssa; VisualId visual; };
struct DynamicItem { float ssa; ObjectId object; VisualId visual; Matrix world; };

template<class Item> struct GraphItems
{
    float ssa=0;
    std::vector<Item> items;
};
// Source FixedMAP::getANY_P enumerates allocation/insertion order, not key order.
// Hash lookup changes no iteration order. Inactive slots and their nested storage
// are retained, matching source clear() and avoiding per-draw key construction.
template<class Value> class GraphLevel
{
public:
    struct Node { std::uint64_t key; Value value; };
    float ssa=0;
    Node& Insert(std::uint64_t key)
    {
        const auto found=indices_.find(key);
        if(found!=indices_.end()) return nodes_[found->second];
        if(active_==nodes_.size()) nodes_.push_back(Node{});
        const std::size_t index=active_++;
        nodes_[index].key=key;
        indices_.emplace(key,index);
        return nodes_[index];
    }
    void Clear() { active_=0;indices_.clear(); }
    void Pointers(std::vector<Node*>& out)
    {
        out.resize(active_);
        for(std::size_t i=0;i<active_;++i) out[i]=&nodes_[i];
    }
    std::size_t Size() const {return active_;}
private:
    std::vector<Node> nodes_;
    std::unordered_map<std::uint64_t,std::size_t> indices_;
    std::size_t active_=0;
};

template<class Item> class OpaqueGraph
{
public:
    typedef GraphLevel<GraphItems<Item>> Textures;
    typedef GraphLevel<Textures> States;
    typedef GraphLevel<States> Constants;
    typedef GraphLevel<Constants> Pixels;
    typedef GraphLevel<Pixels> Vertices;
    bool Empty()const{return vertices_.Size()==0;}
    void Insert(const GroupIdentity& key,const Item& item)
    {
        auto& vs=vertices_.Insert(key.vertex_shader).value;
        auto& ps=vs.Insert(key.pixel_shader).value;
        auto& cs=ps.Insert(key.constants).value;
        auto& st=cs.Insert(key.state).value;
        auto& tex=st.Insert(key.texture_list).value;
        tex.items.push_back(item);
        if(item.ssa>tex.ssa){tex.ssa=item.ssa;
        if(item.ssa>st.ssa){st.ssa=item.ssa;
        if(item.ssa>cs.ssa){cs.ssa=item.ssa;
        if(item.ssa>ps.ssa){ps.ssa=item.ssa;
        if(item.ssa>vs.ssa){vs.ssa=item.ssa;}}}}}
    }
    // Sink.TextureList(id) -> Span<TextureRank>, stable for the whole visit.
    // Sink callbacks represent original binding/draw boundaries, never D3D9 APIs.
    // Binding tokens are typed by callback. The native material/GPU owner resolves them.
    template<class Sink> void Render(Sink& sink,float hzb_vs_textures,const Thresholds& thresholds,bool clear=true)
    {
        Begin(sink,static_cast<Item*>(nullptr));
        vertices_.Pointers(vs_);SortSSA(vs_);
        for(auto* v:vs_)
        {
            sink.VertexShader(v->key);auto& pixels=v->value;pixels.ssa=0;
            pixels.Pointers(ps_);SortSSA(ps_);
            for(auto* p:ps_)
            {
                sink.PixelShader(p->key);auto& constants=p->value;constants.ssa=0;
                constants.Pointers(cs_);SortSSA(cs_);
                for(auto* c:cs_)
                {
                    sink.Constants(c->key);auto& states=c->value;states.ssa=0;
                    states.Pointers(st_);SortSSA(st_);
                    for(auto* s:st_)
                    {
                        sink.State(s->key);auto& textures=s->value;textures.ssa=0;
                        SortTextures(textures,sink,hzb_vs_textures);
                        for(auto* t:tx_)
                        {
                            sink.Textures(t->key);sink.ApplyLightMaterial();
                            auto& items=t->value;items.ssa=0;
                            std::sort(items.items.begin(),items.items.end(),[](const Item& a,const Item& b){return a.ssa>b.ssa;});
                            for(const Item& i:items.items)Draw(sink,i,thresholds);
                            FinishItems(items,clear,static_cast<Item*>(nullptr));
                        }
                        tx_.clear();tx_temp_.clear();if(clear)textures.Clear();
                    }
                    st_.clear();if(clear)states.Clear();
                }
                cs_.clear();if(clear)constants.Clear();
            }
            ps_.clear();if(clear)pixels.Clear();
        }
        vs_.clear();if(clear)vertices_.Clear();
    }
private:
    template<class Nodes> static void SortSSA(Nodes& nodes)
    { std::sort(nodes.begin(),nodes.end(),[](const typename Nodes::value_type& a,const typename Nodes::value_type& b){return a->value.ssa>b->value.ssa;}); }
    template<class Sink> void SortTextures(Textures& textures,Sink& sink,float threshold)
    {
        textures.Pointers(tx_);
        if(tx_.empty())return;
        const std::size_t amount=sink.TextureList(tx_[0]->key).size;
        if(amount<=1){SortSSA(tx_);return;}
        tx_temp_.clear();
        std::size_t selected=0;
        for(auto* n:tx_)
            if(n->value.ssa>threshold)tx_[selected++]=n;else tx_temp_.push_back(n);
        tx_.resize(selected);SortSSA(tx_);
        std::sort(tx_temp_.begin(),tx_temp_.end(),[&](const typename Textures::Node* a,const typename Textures::Node* b){
            const Span<TextureRank> x=sink.TextureList(a->key), y=sink.TextureList(b->key);
            // Source uses the first list's size to select lex2/lex3/lexN.
            if(amount==2 || amount==3)
            {
                for(std::size_t i=0;i<amount;++i){if(x.data[i]<y.data[i])return true;if(x.data[i]>y.data[i])return false;}
                return false;
            }
            return std::lexicographical_compare(x.data,x.data+x.size,y.data,y.data+y.size);
        });
        tx_.insert(tx_.end(),tx_temp_.begin(),tx_temp_.end());
    }
    template<class Sink> static void Begin(Sink& sink,NormalItem*) {sink.World(IdentityMatrix());}
    template<class Sink> static void Begin(Sink&,DynamicItem*) {}
    template<class Sink> static void Draw(Sink& sink,const NormalItem& item,const Thresholds& t)
    {sink.Draw(item.visual,GeometryLOD(item.ssa,t));}
    template<class Sink> static void Draw(Sink& sink,const DynamicItem& item,const Thresholds& t)
    {sink.World(item.world);sink.Object(item.object);sink.ApplyLightMaterial();sink.Draw(item.visual,GeometryLOD(item.ssa,t));}
    static void FinishItems(GraphItems<NormalItem>& items,bool clear,NormalItem*) {if(clear)items.items.clear();}
    // mapMatrix_Render clears items even when render_graph(_clear=false).
    static void FinishItems(GraphItems<DynamicItem>& items,bool,DynamicItem*) {items.items.clear();}
    Vertices vertices_;
    std::vector<typename Vertices::Node*> vs_;
    std::vector<typename Pixels::Node*> ps_;
    std::vector<typename Constants::Node*> cs_;
    std::vector<typename States::Node*> st_;
    std::vector<typename Textures::Node*> tx_,tx_temp_;
};

// Separate source sorted maps are persistent until their own drain. Equal keys
// go left in FixedMAP::insertInAnyWay: LR reverses ties, RL preserves insertion.
// An explicit tree retains that behavior, including unordered (NaN) keys.
class SortedGraph
{
    struct Node {GraphItem item;std::size_t left,right;};
    static const std::size_t NoNode=std::size_t(-1);
    std::vector<Node> nodes_;
    template<class Sink>void Visit(std::size_t i,bool reverse,Sink& sink,const Thresholds& thresholds)
    {
        if(i==NoNode)return;
        const Node& n=nodes_[i];
        Visit(reverse?n.right:n.left,reverse,sink,thresholds);
        sink.Element(n.item.element);sink.World(n.item.world);sink.Object(n.item.object);
        sink.ApplyLightMaterial();sink.Draw(n.item.visual,GeometryLOD(n.item.distance_squared,thresholds));
        Visit(reverse?n.left:n.right,reverse,sink,thresholds);
    }
public:
    void Insert(const GraphItem& item)
    {
        if(nodes_.empty()){nodes_.push_back({item,NoNode,NoNode});return;}
        std::size_t p=0;
        for(;;)
        {
            const bool left=item.distance_squared<=nodes_[p].item.distance_squared;
            const std::size_t next=left?nodes_[p].left:nodes_[p].right;
            if(next!=NoNode){p=next;continue;}
            const std::size_t index=nodes_.size();nodes_.push_back({item,NoNode,NoNode});
            if(left)nodes_[p].left=index;else nodes_[p].right=index;
            return;
        }
    }
    template<class Sink>void Render(bool reverse,Sink& sink,const Thresholds& thresholds)
    {if(!nodes_.empty())Visit(0,reverse,sink,thresholds);nodes_.clear();}
    std::size_t Size() const {return nodes_.size();}
};
}
