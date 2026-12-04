#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace native_lighting_tables
{
// Literal r2_rendertarget.cpp material generator. The source A8L8 luminance
// channel is replicated to RGB; alpha is the untouched specular byte.
inline std::vector<std::uint32_t> Material()
{
    std::vector<std::uint32_t> data(128*256*4);
    for(unsigned m=0;m<4;++m)for(unsigned y=0;y<256;++y)for(unsigned x=0;x<128;++x){
        float ld=float(x)/float(128-1);
        float ls=float(y)/float(256-1)+0.0000001f;
        ls*=std::pow(ld,1.f/32.f);
        float fd=0,fs=0;
        switch(m){
        case 0:fd=std::pow(ld,.75f);fs=std::pow(ls,16.f)*.5f;break;
        case 1:fd=std::pow(ld,.90f);fs=std::pow(ls,24.f);break;
        case 2:fd=ld;fs=std::pow(ls*1.01f,128.f);break;
        default:{float s0=std::fabs(1-std::fabs(.05f*std::sin(33*ld)+ld-ls));
            float s1=std::fabs(1-std::fabs(.05f*std::cos(33*ld*ls)+ld-ls));
            float s2=std::fabs(1-std::fabs(ld-ls));
            fd=ld;fs=std::pow((std::max)((std::max)(s0,s1),s2),24.f)*std::pow(ld,1.f/7.f);break;}
        }
        unsigned d=unsigned((std::max)(0,(std::min)(255,int(std::floor(fd*255.5f)))));
        unsigned s=unsigned((std::max)(0,(std::min)(255,int(std::floor(fs*255.5f)))));
        if(x==127&&y==255)d=s=255;
        data[(m*256+y)*128+x]=d|(d<<8)|(d<<16)|(s<<24);
    }
    return data;
}
struct Point{int x,y;void set(int a,int b){x=a;y=b;}};
template<class Random> inline void Jitter(std::uint32_t (&result)[4],Random& random)
{
    Point samples[8];unsigned count=0;
    while(count<8){Point test;
        // Preserve the literal source call expression/evaluation convention.
        test.set(random(0,256),random(0,256));
        bool valid=true;
        for(unsigned j=0;j<count;++j)if(std::abs(test.x-samples[j].x)+std::abs(test.y-samples[j].y)<32){valid=false;break;}
        if(valid)samples[count++]=test;
    }
    for(unsigned j=0;j<4;++j){const Point& a=samples[j*2];const Point& b=samples[j*2+1];
        // color_rgba(a.x,a.y,b.y,b.x): source D3DCOLOR byte ordering.
        result[j]=std::uint32_t(b.y)|(std::uint32_t(a.y)<<8)|(std::uint32_t(a.x)<<16)|(std::uint32_t(b.x)<<24);
    }
}
}
