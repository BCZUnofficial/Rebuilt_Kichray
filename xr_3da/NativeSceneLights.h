#pragma once
#include "NativeSceneROS.h"
#include "ISpatial.h"
#include "xrXRC.h"

// Required source settings, supplied by the native console/config owner. No R2
// DLL globals are linked, and no lighting values are substituted by constants.
struct NativeSceneLightSettings
{
    bool no_shadows,allow_static_lights,gi_enabled;
    int light_sleep_frames,hemi_samples,gi_photons;
    float slight_fade,sun_lumscale,hemi_scale,smooth_factor,gi_clip,gi_reflectance;
};
class NativeSceneLightOwner;
class NativeSceneLight;
class INativeLightLifecycle
{
public:
    virtual ~INativeLightLifecycle(){}
    virtual void Retiring(NativeSceneLight&)=0;
    virtual void TextureChanged(NativeSceneLight&)=0;
};
struct NativeSceneLightPackage
{
    xr_vector<NativeSceneLight*> v_point,v_spot,v_shadowed;
    void clear();void sort();
};
struct NativeSceneIndirectLight {Fvector P,D;float E;IRender_Sector* S;};

class NativeSceneLight final : public IRender_Light,public ISpatial,public NativeSceneLightData
{
    NativeSceneLightOwner& owner_;
public:
    struct{u32 type:4;u32 bActive:1;u32 bShadow:1;}flags;
    Fvector right;float cone;vis_data hom;u32 frame_render;
    NativeSceneLight* omnipart[6];
    xr_vector<NativeSceneIndirectLight> indirect;u32 indirect_photons;
    // CPU projector recipe names, not legacy Shader/CTexture resources. Source
    // point recipe remains empty: set_texture assigns spot twice in SoC R2.
    shared_str spot_texture,point_texture;
    struct Visibility
    {
        u32 frame2test=0,query_id=~0u,query_order=0;
        u32 query_frame=~0u,last_poll_frame=~0u,last_prepare_frame=~0u,pending_slot=~0u;
        bool visible=true,pending=false,query_valid=false;
        u16 smap_ID=0;
    }vis;
    struct ShadowState
    {
        enum{Counting=0,Working=1,UsingCache=3};int state;u32 frame_sleep;
        xr_vector<u32> invisible; // Scene visual IDs, valid within scene_generation.
        u32 test_count=0,test_current=0,pending_slot=~0u,scene_generation=~0u;
    }shadow_state;
    u32 m_xform_frame=~0u;Fmatrix m_xform;
    explicit NativeSceneLight(NativeSceneLightOwner&);
    ~NativeSceneLight() override;
    void InvalidateLocalVisibility(){vis.visible=true;vis.query_valid=false;vis.frame2test=0;m_xform_frame=~0u;}
    void set_type(LT type) override{if(flags.type!=u32(type)){flags.type=type;InvalidateLocalVisibility();}}
    void set_active(bool) override;
    bool get_active() override{return flags.bActive;}
    void set_shadow(bool b) override{if(flags.bShadow!=b){flags.bShadow=b;InvalidateLocalVisibility();}}
    void set_position(const Fvector&) override;
    void set_rotation(const Fvector&,const Fvector&) override;
    void set_cone(float) override;
    void set_range(float) override;
    void set_virtual_size(float) override{}
    void set_color(const Fcolor& c) override{color.set(c);}
    void set_color(float r,float g,float b) override{color.set(r,g,b,1);}
    void set_texture(LPCSTR) override;
    void spatial_move() override;
    Fvector spatial_sector_point() override;
    IRender_Light* dcast_Light() override{return this;}
    vis_data& get_homdata();
    float get_LOD();
    void xform_calc();
    void Export(NativeSceneLightPackage&);
    void GenerateIndirect();
    void InvalidateShadow();
};

class NativeSceneLightOwner final : public INativeSceneLightOwner
{
    NativeSceneLightSettings& settings_;
    const native_scene::CameraThresholds* thresholds_=nullptr;
    INativeLightLifecycle* lifecycle_=nullptr;
    xr_vector<ref_light> static_lights_;
    xr_vector<ISpatial*> spatial_;
    NativeSceneLightOwner(const NativeSceneLightOwner&)=delete;
    NativeSceneLightOwner& operator=(const NativeSceneLightOwner&)=delete;
public:
    ref_light sun_original,sun_adapted;
    NativeSceneLightPackage package;
    xr_vector<NativeSceneLight*> last_frame;
    xrXRC indirect_xrc;
    explicit NativeSceneLightOwner(NativeSceneLightSettings& settings):settings_(settings){}
    ~NativeSceneLightOwner(){Unload();}
    void Load(IReader* level);
    void Unload();
    NativeSceneLight* Create();
    void Destroyed(NativeSceneLight*);
    void TextureChanged(NativeSceneLight&);
    void SetLifecycle(INativeLightLifecycle* borrowed){lifecycle_=borrowed;}
    const NativeSceneLightSettings& Settings()const{return settings_;}
    void SetThresholds(const native_scene::CameraThresholds& value){thresholds_=&value;}
    const native_scene::CameraThresholds& Thresholds()const{R_ASSERT(thresholds_);return *thresholds_;}
    NativeSceneLight& Checked(IRender_Light&)const;
    void UpdateLights() override;
    float LightLOD(IRender_Light& light) override{return Checked(light).get_LOD();}
    vis_data& LightHOM(IRender_Light& light) override{return Checked(light).get_homdata();}
    void AddLight(IRender_Light&) override;
    IRender_Light& SunAdapted() override{R_ASSERT(sun_adapted);return *sun_adapted;}
    NativeSceneLightData& Describe(IRender_Light& light) override{return Checked(light);}
    xr_vector<ISpatial*>& SpatialScratch() override{return spatial_;}
    int HemiSamples()const override{return settings_.hemi_samples;}
    float HemiScale()const override{return settings_.hemi_scale;}
    float SmoothFactor()const override{return settings_.smooth_factor;}
};
