#pragma once
#include <cmath>
#include <algorithm>

namespace native_water
{
// Appended to WaterSurfaceLight (b4), shared by water colour and refraction.
constexpr unsigned MaxStepRipples=16;
struct GpuStepRipples
{
    float bounds[4]; // min XZ, max XZ of all live rings
    unsigned count, blastMask, padding[2];
    float centerRadius[MaxStepRipples][4];
    float profile[MaxStepRipples][4]; // inverse crest width, slope gain, outer radius squared, trailing separation
};
static_assert(sizeof(GpuStepRipples)==32+MaxStepRipples*32,"Step ripples HLSL layout");

class StepRipples
{
public:
    enum class Source { Foot, Bolt, Bullet, GrenadeEntry, GrenadeBlast };
private:
    static constexpr float BlastLifetime=3.6f;
    struct Shape {
        float life, startRadius, speed, width, widthGrowth, slope, separation, separationGrowth;
    };
    static Shape Profile(Source source,float power)
    {
        switch(source) {
        case Source::Bullet:      return {1.30f,.035f,1.12f,.045f,.04f,.40f,.115f,.10f};
        case Source::Bolt:        return {1.95f,.075f, .77f,.083f,.04f,.34f,.115f,.10f};
        case Source::GrenadeEntry:return {1.75f,.085f, .91f,.090f,.05f,.35f,.145f,.12f};
        case Source::GrenadeBlast:return {BlastLifetime,.24f,2.65f,.22f,.19f,.86f,.49f,.34f};
        default: return {1.7f,.075f,.71f+.19f*power,.065f,.04f,.19f+.14f*power,.115f,.10f};
        }
    }
    struct Contact { float x,y,z,power,birth; Source source; };
    Contact contacts_[MaxStepRipples]={};
    unsigned count_=0;
public:
    void Clear() { count_=0; }
    void Add(float x,float y,float z,float power,float birth,Source source=Source::Foot)
    {
        if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
           !std::isfinite(power) || !std::isfinite(birth)) return;
        unsigned slot=count_;
        if(count_==MaxStepRipples) {
            // Footsteps and a burst of gunfire must not erase a live blast wave.
            for(unsigned i=0;i<count_;++i) {
                const auto& c=contacts_[i];
                if(c.source==Source::GrenadeBlast && birth-c.birth<BlastLifetime) continue;
                if(slot==count_ || c.birth<contacts_[slot].birth) slot=i;
            }
            if(slot==count_) {
                if(source!=Source::GrenadeBlast) return;
                slot=0;
                for(unsigned i=1;i<count_;++i)
                    if(contacts_[i].birth<contacts_[slot].birth) slot=i;
            }
        } else ++count_;
        contacts_[slot]={x,y,z,(std::max)(0.f,(std::min)(power,1.f)),birth,source};
    }
    void Write(float now,GpuStepRipples& out) const
    {
        out.count=0;
        out.blastMask=0;
        for(unsigned i=0;i<count_;++i) {
            const auto& c=contacts_[i];
            const float age=now-c.birth;
            const Shape shape=Profile(c.source,c.power);
            if(!(age>=0.f && age<shape.life)) continue;
            const float t=age/shape.life,tail=1.f-t;
            const float radius=shape.startRadius+shape.speed*age;
            const float width=shape.width+shape.widthGrowth*t;
            const float amplitude=shape.slope*tail*tail*(.4f+.6f*(std::min)(1.f,age*16.f));
            const float outer=radius+width;
            if(out.count==0) {
                out.bounds[0]=c.x-outer; out.bounds[1]=c.z-outer;
                out.bounds[2]=c.x+outer; out.bounds[3]=c.z+outer;
            } else {
                out.bounds[0]=(std::min)(out.bounds[0],c.x-outer);
                out.bounds[1]=(std::min)(out.bounds[1],c.z-outer);
                out.bounds[2]=(std::max)(out.bounds[2],c.x+outer);
                out.bounds[3]=(std::max)(out.bounds[3],c.z+outer);
            }
            float* location=out.centerRadius[out.count];
            location[0]=c.x; location[1]=c.y; location[2]=c.z; location[3]=radius;
            if(c.source==Source::GrenadeBlast) out.blastMask |= 1u << out.count;
            float* profile=out.profile[out.count++];
            profile[0]=1.f/width; profile[1]=amplitude; profile[2]=outer*outer;
            profile[3]=shape.separation+shape.separationGrowth*t;
        }
    }
};
}
