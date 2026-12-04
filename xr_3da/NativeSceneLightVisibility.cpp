#include "stdafx.h"
#include "NativeSceneLightVisibility.h"
#include "xrRender/xrRender_console.h"

void NativeLightVisibilityPrepare(NativeSceneLight& light,INativeLightQueryBridge& queries)
{
    if(int(light.indirect_photons)!=ps_r2_GI_photons)light.GenerateIndirect();
    const u32 frame=Device.dwFrame;
    auto& vis=light.vis;
    if(vis.last_prepare_frame==frame)return;
    const bool continuous=vis.last_prepare_frame==frame-1;
    vis.last_prepare_frame=frame;
    if(vis.pending){
        if(continuous && vis.query_valid && frame-vis.query_frame<=1)return;
        NativeLightVisibilityDiscard(light,queries);
    }
    if(!continuous){vis.visible=true;vis.frame2test=0;}
    if(frame<vis.frame2test)return;
    // An earlier negative cannot hide a light while a current test is pending.
    // Even a stationary camera and lamp can see a moving door or actor.
    vis.visible=true;
    float safe_area=VIEWPORT_NEAR;
    {
        const float a0=deg2rad(Device.fFOV*Device.fASPECT/2.f);
        const float a1=deg2rad(Device.fFOV/2.f);
        const float x0=VIEWPORT_NEAR/_cos(a0);
        const float x1=VIEWPORT_NEAR/_cos(a1);
        const float c=_sqrt(x0*x0+x1*x1);
        safe_area=_max(_max(VIEWPORT_NEAR,_max(x0,x1)),c);
    }
    bool skiptest=false;
    if(ps_r2_ls_flags.test(R2FLAG_EXP_DONT_TEST_UNSHADOWED)&&!light.flags.bShadow)skiptest=true;
    if(skiptest||Device.vCameraPosition.distance_to(light.spatial.sphere.P)<=(light.spatial.sphere.R*1.01f+safe_area)){
        light.vis.visible=true;light.vis.pending=false;
        light.vis.frame2test=frame+::Random.randI(1,3);return;
    }
    light.xform_calc();queries.World(light.m_xform);
    if(!queries.TryBeginLight(light)){vis.frame2test=frame+1;return;}
    vis.pending=true;vis.query_frame=frame;vis.query_valid=true;
    queries.DrawVolume(light);queries.EndLight(vis.query_id);
}
void NativeLightVisibilityUpdate(NativeSceneLight& light,INativeLightQueryBridge& queries)
{
    auto& vis=light.vis;
    const u32 frame=Device.dwFrame;
    if(!vis.pending || vis.last_poll_frame==frame)return;
    if(!vis.query_valid){NativeLightVisibilityDiscard(light,queries);return;}
    vis.last_poll_frame=frame;
    u32 fragments=0;
    if(!queries.TryReadLight(light,fragments)){vis.visible=true;return;}
    vis.pending=false;
    const bool passed=fragments>4;
    vis.visible=passed || frame!=vis.query_frame;
    // A late positive can keep the source's usual visible interval. A late
    // negative only requests a fresh test against the new frame's occluders.
    vis.frame2test=frame+(passed?::Random.randI(10,20):1);
}

void NativeLightVisibilityDiscard(NativeSceneLight& light,INativeLightQueryBridge& queries)
{
    if(light.vis.pending){queries.DiscardLight(light);light.vis.pending=false;}
    light.vis.visible=true;light.vis.query_valid=false;light.vis.frame2test=0;
}
void NativeLightQueryOwners::Add(NativeSceneLight& light)
{
    R_ASSERT(light.vis.pending_slot==~0u);
    lights_.push_back(&light);
    light.vis.pending_slot=u32(lights_.size()-1);
}
void NativeLightQueryOwners::Remove(NativeSceneLight& light)
{
    const u32 slot=light.vis.pending_slot;
    R_ASSERT(slot<lights_.size() && lights_[slot]==&light);
    lights_[slot]=lights_.back();
    lights_[slot]->vis.pending_slot=slot;
    lights_.pop_back();
    light.vis.pending_slot=~0u;
}
void NativeLightQueryOwners::DiscardMissing(u32 frame,INativeLightQueryBridge& queries)
{
    for(u32 i=Count();i>0;--i){
        auto& light=*lights_[i-1];
        if(light.vis.last_prepare_frame!=frame)NativeLightVisibilityDiscard(light,queries);
    }
}
void NativeLightQueryOwners::DiscardAll(INativeLightQueryBridge& queries)
{
    while(!lights_.empty())NativeLightVisibilityDiscard(*lights_.back(),queries);
}
