#pragma once
#include "NativeWaterFootprint.h"
#include <limits>

namespace native_water
{
// Texels cover the level in world XZ. An authored water sheet can extend
// beneath a bank, so its outer mesh edges alone cannot locate the shoreline.
struct ShoreMap
{
    using Point = native_model::Float3;
    float x=0, z=0, cell=0;
    unsigned width=0, height=0;
    std::vector<unsigned char> pixels;

    explicit ShoreMap(const std::vector<native_rain::WaterTriangle>& water)
    {
        if (water.empty()) return;
        x=water.front().p[0].x; z=water.front().p[0].z;
        float right=x, back=z;
        min_y=max_y=water.front().p[0].y;
        for (const auto& tri:water) for (const auto& p:tri.p) {
            x=(std::min)(x,p.x); z=(std::min)(z,p.z);
            right=(std::max)(right,p.x); back=(std::max)(back,p.z);
            min_y=(std::min)(min_y,p.y); max_y=(std::max)(max_y,p.y);
        }
        cell=(std::max)(0.5f,(std::max)(right-x,back-z)/508.f);
        width=unsigned(std::ceil((right-x)/cell))+2;
        height=unsigned(std::ceil((back-z)/cell))+2;
        x-=cell; z-=cell;
        levels.assign(width*height,-std::numeric_limits<float>::infinity());
        pixels.assign(width*height,0);
        for (const auto& t:water) {
            const auto& a=t.p[0]; const auto& b=t.p[1]; const auto& c=t.p[2];
            const float bx=b.x-a.x, bz=b.z-a.z, cx=c.x-a.x, cz=c.z-a.z;
            const float det=bx*cz-bz*cx;
            if (std::abs(det)<1e-8f) continue;
            Visit(t.p,0.f,[&](unsigned i,float px,float pz) {
                const float u=((px-a.x)*cz-(pz-a.z)*cx)/det;
                const float v=(bx*(pz-a.z)-bz*(px-a.x))/det;
                if (u < -1e-5f || v < -1e-5f || u+v > 1.00001f) return;
                const float y=a.y+u*(b.y-a.y)+v*(c.y-a.y);
                // A single XZ texel cannot identify stacked water sheets.
                // Keep the depth response only in such an ambiguous column.
                if (!std::isfinite(levels[i])) pixels[i]=255;
                else if (std::abs(levels[i]-y)>.35f) pixels[i]=0;
                levels[i]=(std::max)(levels[i],y);
            });
        }
    }

    void AddLandTriangle(const Point (&p)[3])
    {
        if (!width) return;
        const float lo=(std::min)({p[0].y,p[1].y,p[2].y}), hi=(std::max)({p[0].y,p[1].y,p[2].y});
        if (lo>max_y || hi<min_y || hi-lo<.0001f) return;
        const Point *a=&p[0], *b=&p[1], *c=&p[2];
        if (a->y>b->y) std::swap(a,b);
        if (b->y>c->y) std::swap(b,c);
        if (a->y>b->y) std::swap(a,b);
        const float margin=.72f*cell;
        Visit(p,margin,[&](unsigned i,float px,float pz) {
            const float y=levels[i];
            if (!pixels[i] || y<lo || y>hi) return;
            // Exact segment where the static triangle meets this water level.
            const float u=(y-lo)/(hi-lo);
            const float sx=a->x+(c->x-a->x)*u, sz=a->z+(c->z-a->z)*u;
            const bool lower=y<b->y || b->y==hi;
            const Point *first=lower?a:b, *last=lower?b:c;
            const float v=(y-first->y)/(last->y-first->y);
            const float dx=first->x+(last->x-first->x)*v-sx;
            const float dz=first->z+(last->z-first->z)*v-sz;
            const float projection=((px-sx)*dx+(pz-sz)*dz)/(std::max)(dx*dx+dz*dz,1e-12f);
            const float along=(std::max)(0.f,(std::min)(1.f,projection));
            const float ex=px-sx-along*dx, ez=pz-sz-along*dz;
            if (ex*ex+ez*ez<=margin*margin) pixels[i]=0;
        });
    }

    void Finish()
    {
        if (!width) return;
        // Capped eight-neighbour distance transform. The two sweeps are done
        // once per level. The GPU interpolates distances over a 16 metre band.
        std::vector<float> dist(pixels.size());
        for (unsigned i=0;i<dist.size();++i) dist[i]=pixels[i]?16.f:0.f;
        const float diagonal=1.41421356f*cell;
        for (unsigned j=1;j+1<height;++j) for (unsigned k=1;k+1<width;++k) {
            const unsigned i=j*width+k;
            dist[i]=(std::min)({dist[i],dist[i-1]+cell,dist[i-width]+cell,
                dist[i-width-1]+diagonal,dist[i-width+1]+diagonal});
        }
        for (unsigned j=height-2;j>0;--j) for (unsigned k=width-2;k>0;--k) {
            const unsigned i=j*width+k;
            dist[i]=(std::min)({dist[i],dist[i+1]+cell,dist[i+width]+cell,
                dist[i+width+1]+diagonal,dist[i+width-1]+diagonal});
        }
        for (unsigned i=0;i<dist.size();++i)
            pixels[i]=static_cast<unsigned char>(dist[i]*(255.f/16.f)+.5f);
    }

private:
    float min_y=0, max_y=0;
    std::vector<float> levels;
    template <class Visitor>
    void Visit(const Point (&p)[3],float margin,Visitor visit)
    {
        const float left=(std::min)({p[0].x,p[1].x,p[2].x})-margin;
        const float right=(std::max)({p[0].x,p[1].x,p[2].x})+margin;
        const float front=(std::min)({p[0].z,p[1].z,p[2].z})-margin;
        const float back=(std::max)({p[0].z,p[1].z,p[2].z})+margin;
        if (right<x || back<z || left>=x+width*cell || front>=z+height*cell) return;
        const int x0=(std::max)(0,int(std::floor((left-x)/cell)));
        const int x1=(std::min)(int(width)-1,int(std::floor((right-x)/cell)));
        const int z0=(std::max)(0,int(std::floor((front-z)/cell)));
        const int z1=(std::min)(int(height)-1,int(std::floor((back-z)/cell)));
        for (int j=z0;j<=z1;++j) for (int k=x0;k<=x1;++k)
            visit(unsigned(j)*width+k,x+(float(k)+.5f)*cell,z+(float(j)+.5f)*cell);
    }
};
}
