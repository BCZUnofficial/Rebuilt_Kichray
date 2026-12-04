#pragma once
#include "NativeEnvironmentSupport.h"
#include "IEnvironmentEffectsRender.h"
#include "NativeWaterImpactSurface.h"

// Draws the submerged bubble trail before the translucent water surface.
class NativeWaterImpactSprites
{
    struct Bubble {Fvector at; float birth,life,radius,rise,drift;};
    NativeEnvironmentGPU gpu_;
    NativeRenderResourcesDX11& core_;
    NativeTextureDX11* bubble_texture_=nullptr;
    std::vector<Bubble> bubbles_;
    std::vector<EnvironmentEffectVertex> vertices_;
    std::vector<u16> indices_;
    u32 random_=187273u;
    bool report_;
    bool reported_=false;

    float RandomUnit() {
        random_=1664525u*random_+1013904223u;
        return float(random_>>8)*(1.f/16777216.f);
    }
    void Retire(float now) {
        bubbles_.erase(std::remove_if(bubbles_.begin(),bubbles_.end(),[now](const Bubble& b){
            const float age=now-b.birth;
            return age<0.f || age>=b.life;
        }),bubbles_.end());
    }
    static constexpr size_t MaxBubbles=256;
    void Append(const Bubble& bubble) {
        if(bubbles_.size()<MaxBubbles) bubbles_.push_back(bubble);
        else *std::min_element(bubbles_.begin(),bubbles_.end(),[](const Bubble& a,const Bubble& b){
            return a.birth<b.birth;
        })=bubble;
    }
    static u32 Tint(float alpha) {
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        const auto light=[](float sky,float hemi,float ambient,float sun){
            return clampr(.075f+.67f*sky+.36f*hemi+.42f*ambient+.21f*sun,.075f,1.f);
        };
        return color_rgba_f(light(env.sky_color.x,env.hemi_color.x,env.ambient.x,env.sun_color.x),
            light(env.sky_color.y,env.hemi_color.y,env.ambient.y,env.sun_color.y),
            light(env.sky_color.z,env.hemi_color.z,env.ambient.z,env.sun_color.z),clampr(alpha,0.f,1.f));
    }
    void Quad(const Fvector& center,float width,float height,u32 rgba,float u0,float v0,float u1,float v1) {
        const u16 base=u16(vertices_.size());
        Fvector left,top,corner;
        left.mul(Device.vCameraRight,-.5f*width);top.mul(Device.vCameraTop,.5f*height);
        EnvironmentEffectVertex v[4];
        corner.add(center,left).add(top);v[0].set(corner,rgba,u0,v0);
        corner.sub(center,left).add(top);v[1].set(corner,rgba,u1,v0);
        corner.add(center,left).sub(top);v[2].set(corner,rgba,u0,v1);
        corner.sub(center,left).sub(top);v[3].set(corner,rgba,u1,v1);
        vertices_.insert(vertices_.end(),v,v+4);
        const u16 idx[]={base,u16(base+1),u16(base+2),u16(base+2),u16(base+1),u16(base+3)};
        indices_.insert(indices_.end(),idx,idx+6);
    }
    bool Flush() {
        if(vertices_.empty())return false;
        auto* view=core_.TextureView(*bubble_texture_);
        NativeEnvironmentStateDX11 state;
        state.blend_mode=1;state.cull_none=true;state.fog=true;
        if(view) {
            const HRESULT hr=gpu_.DrawEffect(NativeEnvironmentFrame(Fidentity),state,vertices_.data(),u32(vertices_.size()),
                                             indices_.data(),u32(indices_.size()),view);
            NativeEnvironmentCheck(hr,"draw submerged bubbles",gpu_);
            core_.InvalidateBindings();
            NativeEnvironmentCount(u32(vertices_.size()),u32(indices_.size()));
            if(report_ && !reported_){
                Msg("* [r4-water-bubbles] frame=%u sprites=%u",Device.dwFrame,u32(vertices_.size()/4));
                reported_=true;
            }
        }
        vertices_.clear();indices_.clear();
        return view!=nullptr;
    }
public:
    NativeWaterImpactSprites(NativeDeviceDX11& device,NativeRenderResourcesDX11& core)
        :gpu_(device),core_(core),report_(strstr(Core.Params,"-r4_impact_profile")!=nullptr) {
        bubbles_.reserve(MaxBubbles);
        vertices_.reserve(MaxBubbles*4);indices_.reserve(MaxBubbles*6);
    }
    ~NativeWaterImpactSprites() {
        core_.ReleaseTexture(bubble_texture_);
    }
    void Prepare() {
        if(!bubble_texture_) bubble_texture_=core_.AcquireTexture("pfx\\pfx_bubble_water");
        core_.PrepareTexture(*bubble_texture_,Device.dwTimeContinual);
        NativeEnvironmentCheck(gpu_.Initialize(),"prepare submerged bubbles",gpu_);
    }
    void Clear() {bubbles_.clear();}
    void Trail(const Fvector& start,const Fvector& end,float birth) {
        Fvector direction;direction.sub(end,start);
        const float length=direction.magnitude();
        if(length<.045f)return;
        direction.div(length);
        // Limit the luminous filament to the visible, near part of a long shot.
        Fvector toEye;toEye.sub(Device.vCameraPosition,start);
        const float nearest=clampr(toEye.dotproduct(direction),0.f,length);
        Fvector nearPoint;nearPoint.mad(start,direction,nearest);
        const float r2=nearPoint.distance_to_sqr(Device.vCameraPosition);
        const float radius=36.f;
        if(r2>=radius*radius)return;
        const float half=std::sqrt(radius*radius-r2);
        const float lo=(std::max)(0.f,nearest-half),hi=(std::min)(length,nearest+half);
        const int count=(std::min)(40,1+int((hi-lo)*8.f));
        for(int i=0;i<count;++i) {
            const float distance=lo+(hi-lo)*(float(i)+.12f+.76f*RandomUnit())/float(count);
            Fvector where;where.mad(start,direction,distance);
            const float edge=(std::min)(distance,length-distance);
            const float scatter=(std::min)(.027f,edge*.2f);
            where.x+=scatter*(2.f*RandomUnit()-1.f);where.z+=scatter*(2.f*RandomUnit()-1.f);
            float surface;
            if(!native_water::ImpactSurfaceAbove(where.x,where.y,where.z,surface))continue;
            const float ceiling=surface-where.y-.002f;
            const float size=(std::min)(.011f+.016f*RandomUnit(),(std::min)(edge*.4f,ceiling*.70f));
            if(size<.003f)continue;
            const float rise=(std::min)(.035f+.047f*RandomUnit(),ceiling-size);
            Append(Bubble{where,birth,.35f+.29f*RandomUnit(),size,rise,(RandomUnit()-.5f)*scatter});
        }
    }
    bool DrawBubbles(float now) {
        Retire(now);
        for(const auto& b:bubbles_) {
            const float t=(now-b.birth)/b.life;
            Fvector center=b.at;
            center.y+=t*b.rise;center.x+=t*b.drift;
            const float diameter=2.f*b.radius*(.8f+.2f*t);
            // Isolate one bubble of the sheet from the rest of the tile.
            Quad(center,diameter,diameter,Tint(.95f*(1.f-t*t)),.018f,.018f,.236f,.236f);
        }
        return Flush();
    }
};
