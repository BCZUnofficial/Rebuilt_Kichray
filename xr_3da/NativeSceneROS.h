#pragma once
#include "NativeSceneEngineHost.h"
#include "xr_collide_defs.h"
class ISpatial;

// Live CPU light metadata owned by the native light system. References returned
// by Describe stay valid for the source light lifetime; no GPU identity or R2
// light object is required. Positions/colors are read at each original use.
struct NativeSceneLightData
{
    Fvector position,direction;
    float range;
    Fcolor color;
    bool is_static;
};
class INativeSceneROSContext
{
public:
    virtual ~INativeSceneROSContext() {}
    virtual IRender_Light& SunAdapted()=0;
    virtual NativeSceneLightData& Describe(IRender_Light&)=0;
    virtual xr_vector<ISpatial*>& SpatialScratch()=0;
    virtual int HemiSamples() const=0;
    virtual float HemiScale() const=0;
    virtual float SmoothFactor() const=0;
};

class NativeSceneROS final : public IRender_ObjectSpecific
{
public:
    enum {HemiSampleCount=26};
    struct Item
    {
        u32 frame_touched;IRender_Light* source;collide::ray_cache cache;
        float test,energy;
    };
    struct Light {IRender_Light* source;float energy;Fcolor color;};
    u32 MODE,dwFrame,dwFrameSmooth;
    xr_vector<Item> track;
    xr_vector<Light> lights;
    bool result[HemiSampleCount];
    collide::ray_cache cache[HemiSampleCount],cache_sun;
    s32 result_count;u32 result_iterator,result_frame;s32 result_sun;
    u32 shadow_gen_frame,shadow_recv_frame;int shadow_recv_slot;
    explicit NativeSceneROS(INativeSceneROSContext&);
    void force_mode(u32 mode) override {MODE=mode;}
    float get_luminocity() override
    {Fvector one;return one.set(1,1,1).div(3.f).dotproduct(approximate);}
    float get_luminocity_hemi() override {return get_hemi();}
    void add(IRender_Light*);
    void update(IRenderable*);
    void update_smooth(IRenderable* object=0);
    float get_hemi(){if(dwFrameSmooth!=Device.dwFrame)update_smooth();return hemi_smooth;}
    float get_sun(){if(dwFrameSmooth!=Device.dwFrame)update_smooth();return sun_smooth;}
    Fvector& get_approximate(){if(dwFrameSmooth!=Device.dwFrame)update_smooth();return approximate;}
private:
    INativeSceneROSContext& context_;
    float hemi_value,hemi_smooth,sun_value,sun_smooth;
    Fvector approximate;
};

// The same source-light owner also supplies Calculate/main admission. An adapter
// delegates those operations and routes every ROS call to this native class.
class INativeSceneLightOwner : public INativeSceneROSContext
{
public:
    virtual void UpdateLights()=0;
    virtual float LightLOD(IRender_Light&)=0;
    virtual vis_data& LightHOM(IRender_Light&)=0;
    virtual void AddLight(IRender_Light&)=0;
};
class NativeSceneLightingBridge final : public INativeSceneLighting
{
    INativeSceneLightOwner& owner_;
public:
    explicit NativeSceneLightingBridge(INativeSceneLightOwner& owner):owner_(owner){}
    void UpdateROS(IRender_ObjectSpecific&,IRenderable&) override;
    void SmoothROS(IRender_ObjectSpecific&,IRenderable&) override;
    float Hemi(IRender_ObjectSpecific&) override;
    float Sun(IRender_ObjectSpecific&) override;
    void UpdateLights() override {owner_.UpdateLights();}
    float LightLOD(IRender_Light& light) override {return owner_.LightLOD(light);}
    vis_data& LightHOM(IRender_Light& light) override {return owner_.LightHOM(light);}
    void AddLight(IRender_Light& light) override {owner_.AddLight(light);}
};
