#pragma once
#include "NativeWorldCombineDX11.h"
#include <cmath>
#include <cstring>

namespace native_combine_source
{
struct Vec4 { float x,y,z,w; };
struct Vertex { Vec4 p, uv[8]; };
struct Constants
{
    float inverse_view[12], current[16], previous[16];
    Vec4 ambient, environment, fog_color, fog_parameters;
    Vec4 sun_color, sun_direction, material;
    Vec4 aa_barrier, aa_weights, aa_kernel, blur;
    Vec4 bloom, middlegray, weights[2], raster;
};
static_assert(sizeof(Constants)==432,"HLSL constant layout");
static_assert(sizeof(Vertex)==144,"Explicit source quad attributes");
inline Vec4 V(float x=0,float y=0,float z=0,float w=0) { return {x,y,z,w}; }
inline void Positions(Vertex (&q)[4],float w,float h,float eps=0.0000100f)
{
    std::memset(q,0,sizeof(q));
    q[0].p=V(eps,h+eps,eps,1);q[1].p=V(eps,eps,eps,1);
    q[2].p=V(w+eps,h+eps,eps,1);q[3].p=V(w+eps,eps,eps,1);
}
inline void Coordinates(Vertex (&q)[4],unsigned slot,float x,float y)
{
    q[0].uv[slot]=V(x,1+y);q[1].uv[slot]=V(x,y);
    q[2].uv[slot]=V(1+x,1+y);q[3].uv[slot]=V(1+x,y);
}
inline void MainQuad(Vertex (&q)[4],float w,float h)
{
    Positions(q,w,h);float x0=.5f/w,y0=.5f/h,x1=(w+.5f)/w,y1=(h+.5f)/h;
    q[0].uv[0]=V(x0,y1);q[1].uv[0]=V(x0,y0);
    q[2].uv[0]=V(x1,y1);q[3].uv[0]=V(x1,y0);
}
inline void BloomBuild(Vertex (&q)[4],float w,float h)
{
    Positions(q,256,256);
    // Preserve the source operation order, not just its simplified constant.
    float one_x=(1.f/w)*((w/2.f)/256.f), one_y=(1.f/h)*((h/2.f)/256.f);
    Coordinates(q,0,.5f/w,.5f/h);Coordinates(q,1,.5f/w+one_x,.5f/h);
    Coordinates(q,2,.5f/w,.5f/h+one_y);Coordinates(q,3,.5f/w+one_x,.5f/h+one_y);
}
inline void Luminance64(Vertex (&q)[4])
{
    Positions(q,64,64,0.0000001f);
    Coordinates(q,0,1.f/256,1.f/256);Coordinates(q,1,3.f/256,1.f/256);
    Coordinates(q,2,1.f/256,3.f/256);Coordinates(q,3,3.f/256,3.f/256);
}
inline void LuminanceReduce(Vertex (&q)[4],float target,float source)
{
    Positions(q,target,target,0.0000001f);
    for(unsigned t=0;t<8;++t)
    {
        float ax=float((t*2+1)%8)/source, ay=float((t/4)*2+1)/source;
        float bx=float(((t+8)*2+1)%8)/source, by=float(((t+8)/4)*2+1)/source;
        q[0].uv[t]=V(ax,1+ay,1+by,bx);q[1].uv[t]=V(ax,ay,by,bx);
        q[2].uv[t]=V(1+ax,1+ay,1+by,1+bx);q[3].uv[t]=V(1+ax,ay,by,1+bx);
    }
}
inline void FastFilter(Vertex (&q)[4],float kernel)
{
    Positions(q,256,256);const float half=.5f/256,delta=(1.f/256)*kernel;
    Coordinates(q,0,half-delta,half-delta);Coordinates(q,1,half+delta,half+delta);
    Coordinates(q,2,half+delta,half-delta);Coordinates(q,3,half-delta,half+delta);
}
inline void Gauss(float (&w)[8],float radius,float scale)
{
    float mag=0;
    for(int i=-7;i<=0;++i)w[-i]=std::exp(-float(i*i)/(2*radius*radius));
    for(int i=0;i<8;++i)mag+=i?2*w[i]:w[i];
    for(int i=0;i<8;++i)w[i]=scale*w[i]/mag;
}
inline void Weights(Vec4 (&weights)[2],float radius,float scale)
{
    float w[8],t[8];Gauss(w,radius,scale);Gauss(t,radius/3.f,scale);
    // Source packs each Gaussian first, then vector-adds the packed weights.
    weights[0]=V(w[1]+t[1],w[2]+t[2],w[3]+t[3],w[4]+t[4]);
    weights[1]=V(w[5]+t[5],w[6]+t[6],w[7]+t[7],w[0]+t[0]);
}
inline void SlowFilter(Vertex (&q)[4],bool vertical)
{
    Positions(q,256,256);const float half=.5f/256,one=1.f/256,two=2.f/256;
    Vec4 a[8];a[0]=V(half,half,half,half);
    if(vertical)a[1]=V(half,a[0].y-one-half,half+one+a[0].z,half);
    else a[1]=V(a[0].x-one-half,half,half,a[0].w+one+half);
    for(unsigned t=2;t<8;++t)
        a[t]=vertical?V(half,a[t-1].y-two,two+a[t-1].z,half):V(a[t-1].x-two,half,half,a[t-1].w+two);
    for(unsigned i=0;i<4;++i)
    {
        const float right=i>=2?1.f:0.f,down=(i%2)==0?1.f:0.f;
        q[i].uv[0]=V(right+a[0].x,down+a[0].y,0,0);
        for(unsigned t=1;t<8;++t)q[i].uv[t]=V(right+a[t].x,down+a[t].y,down+a[t].z,right+a[t].w);
    }
}
inline void FinalQuad(Vertex (&q)[4],float w,float h)
{
    MainQuad(q,w,h);const float dw=1.f/w,dh=1.f/h;
    for(unsigned i=0;i<4;++i)
    {
        float x=q[i].uv[0].x,y=q[i].uv[0].y;
        q[i].uv[1]=V(x-dw,y-dh);q[i].uv[2]=V(x+dw,y+dh);
        q[i].uv[3]=V(x+dw,y-dh);q[i].uv[4]=V(x-dw,y+dh);
        q[i].uv[5]=V(x-dw,y,y,x+dw);q[i].uv[6]=V(x,y-dh,y+dh,x);
    }
}
// Exact source stream declarations: combineVP16, build48, filter144, AA88.
enum QuadLayout { CombineVP,Build,Filter,AA };
inline unsigned Stride(QuadLayout layout)
{ const unsigned strides[]={16,48,144,88};return strides[layout]; }
inline void Pack(void* destination,const Vertex (&q)[4],QuadLayout layout,float width,float height)
{
    for(unsigned v=0;v<4;++v)
    {
        float* dst=reinterpret_cast<float*>(static_cast<unsigned char*>(destination)+v*Stride(layout));
        if(layout==CombineVP)
        {
            dst[0]=2.f*q[v].p.x/width-1.f;dst[1]=2.f*q[v].p.y/height-1.f;
            dst[2]=q[v].uv[0].x;dst[3]=q[v].uv[0].y;continue;
        }
        std::memcpy(dst,&q[v].p,16);dst+=4;
        const unsigned slots=layout==Build?4:(layout==Filter?8:7);
        for(unsigned t=0;t<slots;++t)
        {
            unsigned components=layout==Filter||(layout==AA&&t>=5)?4:2;
            std::memcpy(dst,&q[v].uv[t],components*sizeof(float));dst+=components;
        }
    }
}
inline void FrameConstants(Constants& c,const NativeWorldCombineDX11::Frame& f,float (&saved)[16])
{
    std::memset(&c,0,sizeof(c));
    std::memcpy(c.inverse_view,f.inverse_view,sizeof(c.inverse_view));
    std::memcpy(c.current,f.projection,sizeof(c.current));
    for(unsigned r=0;r<4;++r)for(unsigned col=0;col<4;++col)
        c.previous[r*4+col]=saved[r*4]*f.inverse_view[col]+saved[r*4+1]*f.inverse_view[4+col]+saved[r*4+2]*f.inverse_view[8+col]+saved[r*4+3]*f.inverse_view[12+col];
    std::memcpy(saved,f.view_projection,sizeof(saved));
    float* ambient=&c.ambient.x;float* env=&c.environment.x;
    for(unsigned i=0;i<3;++i)
    {
        const float a=f.ambient[i]*2;
        ambient[i]=(a>.001f?a:.001f)*f.ambient_scale;
        env[i]=(f.sky_color[i]*2+0.0000100f)*(2*f.hemisphere_scale);
    }
    c.environment.w=f.environment_weight;
    c.fog_color=V(f.fog_color[0],f.fog_color[1],f.fog_color[2],0);
    std::memcpy(&c.fog_parameters,f.fog_parameters,16);
    std::memcpy(&c.sun_color,f.sun_color,16);std::memcpy(&c.sun_direction,f.sun_direction_eye,16);
    c.material.w=f.material;
    c.aa_barrier=V(f.aa_barrier[0],f.aa_barrier[1],f.aa_barrier[2],0);
    c.aa_weights=V(f.aa_weights[0],f.aa_weights[1],f.aa_weights[2],0);
    c.aa_kernel=V(f.aa_kernel,f.aa_kernel,f.aa_kernel,0);
    const float scale=f.motion_blur/2.f;c.blur=V(scale/12.f,-scale/12.f,0,0);
}
inline void Adapt(Constants& c,const NativeWorldCombineDX11::Frame& f,float& bloom,float& luminance)
{
    bloom=.9f*bloom+.1f*f.bloom_speed*f.time_delta;
    c.bloom=V(f.bloom_threshold,f.bloom_threshold,f.bloom_threshold,bloom);
    luminance=.9f*luminance+.1f*f.time_delta*f.tonemap_adaptation;
    float amount=f.tonemap?f.tonemap_amount:0;
    // Literal Fvector3::lerp: (1-t)*a + t*b.
    c.middlegray=V((1-amount)*1+amount*f.tonemap_middlegray,
        (1-amount)*0+amount*1,(1-amount)*1+amount*f.tonemap_low_luminance,luminance);
}
}
