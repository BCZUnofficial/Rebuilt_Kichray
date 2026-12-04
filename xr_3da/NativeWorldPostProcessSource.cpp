#include "NativeWorldPostProcessSource.h"

namespace native_postprocess_source
{
namespace
{
int ClampByte(int value){return value<0?0:(value>255?255:value);}
int Channel(std::uint32_t c,unsigned shift){return int((c>>shift)&255);}
int Abs(int v){return v<0?-v:v;}
void Set(Vertex& v,float x,float y,std::uint32_t c,std::uint32_t g,
    float u0,float v0,float u1,float v1,float u2,float v2)
{
    v.position[0]=x;v.position[1]=y;v.position[2]=epsilon_small;v.position[3]=1.f;
    v.color=c;v.gray=g;v.uv[0][0]=u0;v.uv[0][1]=v0;
    v.uv[1][0]=u1;v.uv[1][1]=v1;v.uv[2][0]=u2;v.uv[2][1]=v2;
}
}
bool Needed(const Parameters& p)
{
    const bool blur=p.blur>0.001f,gray=p.gray>0.001f,noise=p.noise>0.001f;
    const bool dual=p.duality_h>0.001f||p.duality_v>0.001f;
    const bool base=Abs(Channel(p.color_base,16)-127)>2||Abs(Channel(p.color_base,8)-127)>2||Abs(Channel(p.color_base,0)-127)>2;
    const bool add=Channel(p.color_add,16)>2||Channel(p.color_add,8)>2||Channel(p.color_add,0)>2;
    return blur||gray||noise||dual||base||add;
}
void Duality(Parameters& p,std::uint32_t target_width,std::uint32_t target_height,
    std::uint32_t device_height,float (&right)[4],float (&left)[4])
{
    const float tw=float(target_width),th=float(target_height);
    if(target_height!=device_height)p.blur=1.f;
    const float shift_x=(.5f/tw)*p.blur,shift_y=(.5f/th)*p.blur;
    const float p0x=.5f/tw+shift_x,p0y=.5f/th+shift_y;
    const float p1x=(tw+.5f)/tw+shift_x,p1y=(th+.5f)/th+shift_y;
    const float u=p.duality_h*.5f,v=p.duality_v*.5f;
    right[0]=p0x;right[1]=p0y;right[2]=p1x-u;right[3]=p1y-v;
    left[0]=p0x+u;left[1]=p0y+v;left[2]=p1x;left[3]=p1y;
}
bool Pack(Parameters& p,History& history,const Frame& f,const Callbacks& callbacks,Packed& out)
{
    if(!callbacks.floor||!callbacks.ceil||!callbacks.random||!f.width||!f.height||!f.noise_width||!f.noise_height)return false;
    const int gray=ClampByte(callbacks.floor((1-p.gray)*255.f));
    const int noise=ClampByte(callbacks.floor((1-p.noise)*255.f));
    const std::uint32_t color=(p.color_base&0x00ffffff)|(std::uint32_t(noise)<<24);
    const std::uint32_t gray_color=(p.color_gray&0x00ffffff)|(std::uint32_t(gray)<<24);
    float r[4],l[4];Duality(p,f.width,f.height,f.height,r,l);
    const std::uint32_t tw=std::uint32_t(callbacks.ceil(float(f.noise_width)*p.noise_scale+epsilon_small));
    const std::uint32_t th=std::uint32_t(callbacks.ceil(float(f.noise_height)*p.noise_scale+epsilon_small));
    if(!tw||!th)return false;
    history.noise_time-=f.time_delta;
    if(history.noise_time<0)
    {
        history.shift_w=std::uint32_t(callbacks.random(callbacks.owner,int(tw?tw:1)));
        history.shift_h=std::uint32_t(callbacks.random(callbacks.owner,int(th?th:1)));
        const float fps_time=1/p.noise_fps;
        while(history.noise_time<0)history.noise_time+=fps_time;
    }
    const float n0x=(float(history.shift_w)+.5f)/tw,n0y=(float(history.shift_h)+.5f)/th;
    const std::uint32_t cnt_w=f.width/tw,cnt_h=f.height/th;
    const float n1x=n0x+float(cnt_w)+1,n1y=n0y+float(cnt_h)+1;
    const float w=float(f.width),h=float(f.height),du=f.offset_u,dv=f.offset_v;
    Set(out.vertices[0],du+0,dv+h,color,gray_color,r[0],r[3],l[0],l[3],n0x,n1y);
    Set(out.vertices[1],du+0,dv+0,color,gray_color,r[0],r[1],l[0],l[1],n0x,n0y);
    Set(out.vertices[2],du+w,dv+h,color,gray_color,r[2],r[3],l[2],l[3],n1x,n1y);
    Set(out.vertices[3],du+w,dv+0,color,gray_color,r[2],r[1],l[2],l[1],n1x,n0y);
    out.brightness[0]=Channel(p.color_add,16)/255.f;
    out.brightness[1]=Channel(p.color_add,8)/255.f;
    out.brightness[2]=Channel(p.color_add,0)/255.f;out.brightness[3]=0;
    return true;
}
}
