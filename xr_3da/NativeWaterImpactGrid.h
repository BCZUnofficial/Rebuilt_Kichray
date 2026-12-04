#pragma once
#include "NativeWaterFootprint.h"
#include "NativeWaterImpactEvent.h"
#include <limits>

namespace native_water
{
class ImpactGrid
{
    using Vec=native_water_impact::Vec3;
    using Span=native_water_impact::Span;
    struct Range {double lo=0,hi=1;};
    struct Triangle {
        native_model::Float3 p[3];
        double invDet=0;
        void Bary(const Vec& pnt,double& b,double& c) const {
            const double x=double(pnt.x)-p[0].x,z=double(pnt.z)-p[0].z;
            b=(x*(p[2].z-p[0].z)-z*(p[2].x-p[0].x))*invDet;
            c=(z*(p[1].x-p[0].x)-x*(p[1].z-p[0].z))*invDet;
        }
        double Height(double b,double c) const {
            return p[0].y+b*(p[1].y-p[0].y)+c*(p[2].y-p[0].y);
        }
        bool At(const Vec& pnt,double& height) const {
            double b,c; Bary(pnt,b,c);
            height=Height(b,c);
            return invDet && b>=-.000002 && c>=-.000002 && b+c<=1.000002;
        }
        // Intersect a segment with the three vertical sides of the water triangle.
        bool Project(const Vec& a,const Vec& b,Range& r,double& ya,double& yb) const {
            if(!invDet)return false;
            double u,v,s,t; Bary(a,u,v); Bary(b,s,t);
            ya=Height(u,v); yb=Height(s,t);
            return Clip(r,u+.0000001,s+.0000001) && Clip(r,v+.0000001,t+.0000001)
                && Clip(r,1.0000001-u-v,1.0000001-s-t);
        }
    };
    // Clip to the affine halfspace whose value at segment t=0/1 is a/b.
    static bool Clip(Range& r,double a,double b) {
        if(a<0 && b<0)return false;
        if(a<0)r.lo=(std::max)(r.lo,a/(a-b));
        if(b<0)r.hi=(std::min)(r.hi,a/(a-b));
        return r.lo<=r.hi;
    }
    struct Sheet {
        std::vector<Triangle> tris;
        std::vector<unsigned> cells;
        double x=0,z=0,scale=0,syMax=-(std::numeric_limits<float>::max)();
        unsigned w=0,h=0;
        void Build(const std::vector<native_rain::WaterTriangle>& src,native_rain::WaterGrid& grid) {
            x=grid.x;z=grid.z;scale=grid.inverse_cell;w=grid.width;h=grid.height;
            cells.swap(grid.lookup);
            tris.reserve(src.size());
            for(const auto& t:src) {
                Triangle out={{t.p[0],t.p[1],t.p[2]}};
                double det=(double(t.p[1].x)-t.p[0].x)*(double(t.p[2].z)-t.p[0].z)
                          -(double(t.p[2].x)-t.p[0].x)*(double(t.p[1].z)-t.p[0].z);
                if(std::abs(det)>1e-8)out.invDet=1./det;
                for(auto& p:t.p)syMax=(std::max)(syMax,double(p.y));
                tris.push_back(out);
            }
        }
        template<class Visit> void Column(const Vec& p,Visit visit) const {
            const double u=(p.x-x)*scale,v=(p.z-z)*scale;
            if(!(u>=0 && u<w && v>=0 && v<h))return;
            const unsigned id=unsigned(v)*w+unsigned(u);
            for(unsigned j=cells[id];j<cells[id+1];++j){
                double y;if(tris[cells[j]].At(p,y))visit(y);
            }
        }
        // Traverse only crossed cells. A long diagonal ray costs O(width+height),
        // not all cells of its enclosing rectangle. Shared triangle IDs are deduplicated.
        void Along(const Vec& a,const Vec& b,std::vector<unsigned>& hits) const {
            if(!w || !h)return;
            const double ax=(a.x-x)*scale,az=(a.z-z)*scale,bx=(b.x-x)*scale,bz=(b.z-z)*scale;
            Range r;
            if(!Clip(r,ax,bx) || !Clip(r,az,bz) || !Clip(r,w-ax,w-bx) || !Clip(r,h-az,h-bz))return;
            const double dx=bx-ax,dz=bz-az;
            int u=(std::max)(0,(std::min)(int(w)-1,int(std::floor(ax+dx*r.lo))));
            int v=(std::max)(0,(std::min)(int(h)-1,int(std::floor(az+dz*r.lo))));
            const int du=dx>0?1:-1,dv=dz>0?1:-1;
            const double inf=std::numeric_limits<double>::infinity();
            double tx=dx?(double(u+(du>0))-ax)/dx:inf;
            double tz=dz?(double(v+(dv>0))-az)/dz:inf;
            const double stepx=dx?1/std::abs(dx):inf,stepz=dz?1/std::abs(dz):inf;
            // A large triangle can be present in dozens of consecutive cells.
            // Filter these repeats before sorting; collisions only add candidates.
            unsigned recent[64];std::fill(recent,recent+64,~0u);
            while(u>=0 && v>=0 && u<int(w) && v<int(h)) {
                const unsigned id=unsigned(v)*w+unsigned(u);
                for(unsigned k=cells[id];k<cells[id+1];++k) {
                    const unsigned tri=cells[k];unsigned& last=recent[tri&63];
                    if(last!=tri){hits.push_back(tri);last=tri;}
                }
                const double next=(std::min)(tx,tz);
                if(next>r.hi)break;
                if(tx==next){u+=du;tx+=stepx;}
                if(tz==next){v+=dv;tz+=stepz;}
            }
            std::sort(hits.begin(),hits.end());
            hits.erase(std::unique(hits.begin(),hits.end()),hits.end());
        }
    };
    Sheet water_,bed_;
    static bool Finite(const Vec& p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
    // The bottom contact belongs to the water; geometry below the basin does not.
    static constexpr double BedSkin=.025;
    struct Piece {double lo,hi;unsigned flags;};
public:
    ImpactGrid(native_rain::WaterGrid& waterGrid,const std::vector<native_rain::WaterTriangle>& water,
               const std::vector<native_rain::WaterTriangle>& bed) {
        water_.Build(water,waterGrid);
        native_rain::WaterGrid bedGrid(bed);
        bed_.Build(bed,bedGrid);
    }
    // Resolve foot contacts against the same top sheet and depth window as before.
    bool FootHeight(const Vec& p,float& height) const {
        double nearest=1;
        water_.Column(p,[&](double y){
            const double d=y-p.y;
            if(d>=-.025 && d<=.9 && std::abs(d)<nearest){nearest=std::abs(d);height=float(y);}
        });
        return nearest<1;
    }
    bool SurfaceAbove(const Vec& p,float& height,double minDepth,bool requireBed=false) const {
        if(!Finite(p) || p.y+minDepth>water_.syMax)return false;
        double nearest=std::numeric_limits<double>::infinity();
        water_.Column(p,[&](double top){
            if(top<p.y+minDepth || top>=nearest)return;
            bool hasBed=false,belowBed=false;
            bed_.Column(p,[&](double ground){
                if(ground<=top+BedSkin) {
                    hasBed=true;
                    if(p.y<ground-BedSkin) belowBed=true;
                }
            });
            if(!belowBed && (hasBed || !requireBed)) nearest=top;
        });
        if(!std::isfinite(nearest))return false;
        height=float(nearest);return true;
    }
    unsigned Trace(const Vec& a,const Vec& b,Span* out,unsigned capacity) const {
        using namespace native_water_impact;
        if(!out || !capacity || !Finite(a) || !Finite(b) || (a.x==b.x && a.y==b.y && a.z==b.z)
           || (std::min)(a.y,b.y)>water_.syMax+.00001)return 0;
        std::vector<unsigned> waters,beds;
        water_.Along(a,b,waters);
        if(waters.empty())return 0;
        bed_.Along(a,b,beds);
        // Project each terrain candidate once, even when a horizontal shot
        // traverses many water triangles or several sheets occupy the same XZ.
        struct BedSlice {Range range;double h0,h1;};
        std::vector<BedSlice> slices;
        for(unsigned id:beds) {
            BedSlice slice;
            if(bed_.tris[id].Project(a,b,slice.range,slice.h0,slice.h1)
                && Clip(slice.range,slice.h0-BedSkin-a.y,slice.h1-BedSkin-b.y))slices.push_back(slice);
        }
        std::vector<Piece> pieces;
        std::vector<Range> blocks;
        for(unsigned id:waters){
            Range wet;double h0,h1;
            if(!water_.tris[id].Project(a,b,wet,h0,h1))continue;
            double d0=h0-a.y,d1=h1-b.y;
            if(std::abs(d0)<.00001)d0=0;
            if(std::abs(d1)<.00001)d1=0;
            if((d0==0 && d1==0) || !Clip(wet,d0,d1))continue;
            // t=1 is owned by this segment; t=0 belongs to the previous one.
            // A terminal hit exactly on the sheet carries an entry-only, zero-length span.
            const double crossing=d1!=d0 ? -d0/(d1-d0) : -1;
            const bool entry=d0<0 && d1>=0 && std::abs(crossing-wet.lo)<1e-8;
            const bool exit=d0>0 && d1<=0 && std::abs(crossing-wet.hi)<1e-8;
            blocks.clear();
            for(const auto& slice:slices) {
                Range blocked={(std::max)(wet.lo,slice.range.lo),(std::min)(wet.hi,slice.range.hi)};
                if(blocked.lo<=blocked.hi && Clip(blocked,h0-slice.h0+BedSkin,h1-slice.h1+BedSkin))
                    blocks.push_back(blocked);
            }
            std::sort(blocks.begin(),blocks.end(),[](const Range& x,const Range& y){return x.lo<y.lo;});
            double start=wet.lo;
            auto add=[&](double lo,double hi){
                unsigned f=(entry && lo==wet.lo?EnterSurface:0u)|(exit && hi==wet.hi?ExitSurface:0u);
                if(hi>lo || f)pieces.push_back({lo,hi,f});
            };
            for(const auto& block:blocks){
                if(block.lo>start)add(start,block.lo);
                start=(std::max)(start,block.hi);
            }
            if(start<wet.hi || (blocks.empty() && wet.hi==wet.lo))add(start,wet.hi);
        }
        std::sort(pieces.begin(),pieces.end(),[](const Piece& x,const Piece& y){return x.lo<y.lo;});
        unsigned n=0;
        for(auto& p:pieces){
            if(n && p.lo<=double(out[n-1].end)+.0000005){
                auto& s=out[n-1];
                if(std::abs(p.lo-s.begin)<.0000005)s.flags|=p.flags&EnterSurface;
                if(p.hi>double(s.end)+.0000005)s.flags=(s.flags&EnterSurface)|(p.flags&ExitSurface);
                else if(std::abs(p.hi-s.end)<.0000005)s.flags|=p.flags&ExitSurface;
                s.end=(std::max)(s.end,float(p.hi));
            }else {
                if(n==capacity)break;
                out[n++]={float(p.lo),float(p.hi),p.flags};
            }
        }
        return n;
    }
};
}
