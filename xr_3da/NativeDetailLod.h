#pragma once
#include "NativeDetailPacking.h"
#include <algorithm>
#include <cmath>

namespace native_detail_lod {
using Index=std::uint16_t;
using Vertex=native_detail_packing::Vertex;
struct Row { Index left,right; };
struct Card {
    std::vector<Index> points, faces;
    std::vector<Row> rows;
    std::vector<unsigned> diagonals;
    bool omit=false;
};

inline unsigned Root(std::vector<unsigned>& parents,unsigned i)
{
    while(parents[i]!=i){parents[i]=parents[parents[i]];i=parents[i];}
    return i;
}

// Only treat indexed strips covering the same upright rectangle of the atlas
// as interchangeable blades. Check both triangle halves of every UV band.
inline bool ReadCard(Card& card,const Vertex* v,int min_u,int max_u,int min_v,int max_v)
{
    unsigned n=unsigned(card.points.size());
    if(n<4 || n%2 || card.faces.size()!=3*(n-2))return false;
    std::vector<Index> left,right;
    for(Index i:card.points){
        if(std::abs(int(v[i].u)-min_u)<=2)left.push_back(i);
        else if(std::abs(int(v[i].u)-max_u)<=2)right.push_back(i);
        else return false;
    }
    if(left.size()!=n/2 || right.size()!=n/2)return false;
    auto above=[v](Index a,Index b){return v[a].v<v[b].v;};
    std::sort(left.begin(),left.end(),above);std::sort(right.begin(),right.end(),above);
    for(unsigned i=0;i<n/2;++i){
        if(std::abs(int(v[left[i]].v)-int(v[right[i]].v))>2 ||
           (i && v[left[i]].v-v[left[i-1]].v<=4))return false;
        card.rows.push_back({left[i],right[i]});
    }
    if(v[left.front()].v-min_v>2 || max_v-v[left.back()].v>2)return false;
    if(v[left.front()].y+v[right.front()].y<=v[left.back()].y+v[right.back()].y)return false;
    for(unsigned row=1;row<card.rows.size();++row){
        Index band[]={left[row-1],right[row-1],left[row],right[row]};
        unsigned count=0,both=0,shared=15;
        for(size_t j=0;j<card.faces.size();j+=3){
            unsigned mask=0;
            for(unsigned k=0;k<4;++k)
                if(std::find(&card.faces[j],&card.faces[j]+3,band[k])!=&card.faces[j]+3)mask|=1u<<k;
            if(mask==7 || mask==11 || mask==13 || mask==14){++count;both|=mask;shared&=mask;}
        }
        if(count!=2 || both!=15 || (shared!=6 && shared!=9))return false;
        card.diagonals.push_back(shared);
    }
    return true;
}

inline float ProjectedTriangleArea(const Vertex& a,const Vertex& b,const Vertex& c)
{
    const float ux=b.x-a.x,uy=b.y-a.y,uz=b.z-a.z;
    const float vx=c.x-a.x,vy=c.y-a.y,vz=c.z-a.z;
    const float nx=uy*vz-uz*vy,ny=uz*vx-ux*vz,nz=ux*vy-uy*vx;
    // Mean side projection over azimuth, with a contribution for a downward view.
    return std::sqrt(nx*nx+nz*nz)+.25f*std::abs(ny);
}
inline float BandArea(const Card& card,const Vertex* v,unsigned start,unsigned end)
{
    const Row a=card.rows[start],b=card.rows[end];
    if(card.diagonals[start]==9)
        return ProjectedTriangleArea(v[a.left],v[a.right],v[b.right])+
               ProjectedTriangleArea(v[a.left],v[b.right],v[b.left]);
    return ProjectedTriangleArea(v[a.left],v[a.right],v[b.left])+
           ProjectedTriangleArea(v[a.right],v[b.right],v[b.left]);
}
inline bool Fits(const Card& card,const Vertex* v,unsigned start,unsigned end,float tolerance2)
{
    float original_area=0.f;
    for(unsigned i=start;i<end;++i)original_area+=BandArea(card,v,i,i+1);
    if(BandArea(card,v,start,end)>1.015f*original_area)return false;
    for(unsigned i=start+1;i<end;++i){
        for(unsigned side=0;side<2;++side){
            auto point=[&](unsigned n)->const Vertex&{return v[side?card.rows[n].right:card.rows[n].left];};
            const auto& a=point(start);const auto& b=point(end);const auto& q=point(i);
            const float t=float(q.v-a.v)/float(b.v-a.v);
            const float dx=a.x+(b.x-a.x)*t-q.x,dy=a.y+(b.y-a.y)*t-q.y,dz=a.z+(b.z-a.z)*t-q.z;
            if(dx*dx+dy*dy+dz*dz>tolerance2)return false;
        }
    }
    return true;
}

inline std::vector<Index> Build(const Vertex* v,unsigned nv,const Index* indices,unsigned ni)
{
    // Complex detail meshes (rocks, flowers, custom meshes) keep their authored topology.
    if(nv<12 || nv>256 || ni>3*256 || !ni || ni%3)return {};
    int min_u=v[0].u,max_u=min_u,min_v=v[0].v,max_v=min_v;
    float min_y=v[0].y,max_y=min_y;
    std::vector<unsigned> parents(nv);
    for(unsigned i=0;i<nv;++i){
        parents[i]=i;
        min_u=(std::min)(min_u,int(v[i].u));max_u=(std::max)(max_u,int(v[i].u));
        min_v=(std::min)(min_v,int(v[i].v));max_v=(std::max)(max_v,int(v[i].v));
        min_y=(std::min)(min_y,v[i].y);max_y=(std::max)(max_y,v[i].y);
    }
    if(max_u-min_u<=4 || max_v-min_v<=4 || !(max_y>min_y))return {};
    for(unsigned i=0;i<ni;i+=3){
        const unsigned root=Root(parents,indices[i]);
        parents[Root(parents,indices[i+1])]=root;
        parents[Root(parents,indices[i+2])]=root;
    }
    std::vector<Card> grouped(nv);
    for(unsigned i=0;i<nv;++i)grouped[Root(parents,i)].points.push_back(Index(i));
    for(unsigned i=0;i<ni;i+=3){
        auto& faces=grouped[Root(parents,indices[i])].faces;
        faces.insert(faces.end(),indices+i,indices+i+3);
    }
    std::vector<Card*> ground;
    unsigned upright=0;
    for(auto& card:grouped){
        if(card.points.empty())continue;
        if(!ReadCard(card,v,min_u,max_u,min_v,max_v))return {};
        if(card.rows.size()>2){++upright;continue;}
        const auto& top=card.rows.front();
        if((std::max)(v[top.left].y,v[top.right].y)<min_y+.58f*(max_y-min_y))ground.push_back(&card);
    }
    if(upright<2)return {};

    // Keep edge-on coverage around the base. Of the short overlapping leaves,
    // remove the one whose direction is best represented by its two neighbours.
    // A missing or ambiguous radial direction simply keeps the original leaf.
    const size_t remove=ground.size()/3;
    struct Direction {float x,z;Card* card;};
    std::vector<Direction> directions;
    for(auto* card:ground){
        const auto& a=card->rows.front();const auto& b=card->rows.back();
        float x=v[a.left].x+v[a.right].x-v[b.left].x-v[b.right].x;
        float z=v[a.left].z+v[a.right].z-v[b.left].z-v[b.right].z;
        const float len=std::sqrt(x*x+z*z);
        if(len>1.e-5f)directions.push_back({x/len,z/len,card});
    }
    for(size_t k=0;k<remove && directions.size()>3;++k){
        unsigned best=0;float best_score=-2.f;
        for(unsigned i=0;i<directions.size();++i){
            const auto& a=directions[i];
            float left=-1.f,right=-1.f;
            for(const auto& b:directions)if(a.card!=b.card){
                float dot=a.x*b.x+a.z*b.z;
                float& nearest=a.x*b.z-a.z*b.x<0 ? left:right;
                nearest=(std::max)(nearest,dot);
            }
            const float score=(std::min)(left,right);
            if(score>best_score){best_score=score;best=i;}
        }
        if(best_score<0.f)break;
        directions[best].card->omit=true;
        directions.erase(directions.begin()+best);
    }
    const float tolerance=.17f*(max_y-min_y);
    std::vector<Index> result;
    for(const auto& card:grouped){
        if(card.points.empty() || card.omit)continue;
        if(card.rows.size()==2){result.insert(result.end(),card.faces.begin(),card.faces.end());continue;}
        for(unsigned first=0;first+1<card.rows.size();){
            unsigned last=unsigned(card.rows.size()-1);
            while(last>first+1 && !Fits(card,v,first,last,tolerance*tolerance))--last;
            const Row a=card.rows[first],b=card.rows[last];
            if(card.diagonals[first]==9){
                const Index q[]={a.left,a.right,b.right,b.right,b.left,a.left};
                result.insert(result.end(),q,q+6);
            }else{
                const Index q[]={a.left,a.right,b.left,b.left,a.right,b.right};
                result.insert(result.end(),q,q+6);
            }
            first=last;
        }
    }
    if(result.size()>=ni)result.clear();
    return result;
}
}
