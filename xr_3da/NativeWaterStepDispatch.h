#pragma once
#include "NativeWaterStepQueue.h"
#include "NativeWaterImpactQueue.h"
#include "NativeWorldScene.h"
#include "NativeWorldLightPasses.h"
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include "NativeLensWeather.h"

namespace native_water {
inline void DispatchImpacts(NativeWorldDrawContextDX11& draw,const Impacts& batch) {
    static const bool profile=strstr(Core.Params,"-r4_impact_profile")!=nullptr;
    for(unsigned i=0;i<batch.count;++i) {
        const Impact& e=batch.events[i];
        const unsigned age=Device.dwTimeGlobal-e.timeMs;
        if(age>300) continue;
        Fvector start,end;
        start.set(e.start.x,e.start.y,e.start.z);
        end.set(e.end.x,e.end.y,e.end.z);
        const float birth=Device.fTimeGlobal-.001f*float(age);
        using Source=StepRipples::Source;
        Source source;
        const char* name;
        switch(e.kind) {
        case native_water_impact::Bullet: source=Source::Bullet; name="bullet"; break;
        case native_water_impact::Bolt: source=Source::Bolt; name="bolt"; break;
        case native_water_impact::GrenadeEntry: source=Source::GrenadeEntry; name="grenade_entry"; break;
        case native_water_impact::GrenadeBlast: source=Source::GrenadeBlast; name="grenade_blast"; break;
        default: continue;
        }
        const bool entry=(e.flags & native_water_impact::EnterSurface)!=0;
        if(entry) draw.AddWaterImpact(start,source,birth);
        if(source==Source::Bullet && start.distance_to_sqr(end)>1.e-6f)
            draw.AddWaterBubbles(start,end,birth);
        if(profile) Msg("* [r4-water-impact] frame=%u kind=%s entry=%u start=%.3f,%.3f,%.3f end=%.3f,%.3f,%.3f age_ms=%u",
            Device.dwFrame,name,unsigned(entry),start.x,start.y,start.z,end.x,end.y,end.z,age);
    }
}
inline void DispatchSteps(NativeWorldScene& scene, NativeWorldLightPasses& lights,
                          native_rain::LensDrops& lens, bool menu) {
    StepContacts batch;
    WaterSteps().Take(batch);
    Impacts impacts;
    WaterImpacts().Take(impacts);
    if((!batch.count && !impacts.count) || menu || Device.dwPrecacheFrame || Device.Paused() ||
        !g_pGamePersistent || !g_pGameLevel || !g_pGameLevel->bReady) return;

    DispatchImpacts(scene.DrawContext(),impacts);
    static const bool profile=strstr(Core.Params,"-r4_step_profile")!=nullptr;
    for(unsigned i=0;i<batch.count;++i) {
        const auto& e=batch.contacts[i];
        const unsigned age=Device.dwTimeGlobal-e.timeMs;
        if(age>250) continue;
        Fvector foot; foot.set(e.x,e.y,e.z);
        const bool player=(e.flags & native_water_step::ViewActor)!=0;
        if(!player && foot.distance_to_sqr(Device.vCameraPosition)>45.f*45.f) continue;
        float waterY;
        if(!lights.StepWaterHeight(foot,waterY)) continue;

        Fvector surface=foot; surface.y=waterY;
        scene.DrawContext().AddWaterStep(surface,e.power,Device.fTimeGlobal-.001f*float(age));
        const unsigned previousDrops=lens.Count();
        if(player) lens.SplashStep(Device.vCameraDirection.y,NativeLensDaylight(g_pGamePersistent->Environment().CurrentEnv));
        if(profile) Msg("* [r4-water-step] frame=%u actor=%u player=%u leg=%s x=%.3f y=%.3f z=%.3f foot_y=%.3f pitch_y=%.3f age_ms=%u lens_added=%u",
            Device.dwFrame,e.owner,unsigned(player),(e.flags & native_water_step::RightFoot)?"right":"left",
            e.x,waterY,e.z,e.y,Device.vCameraDirection.y,age,lens.Count()-previousDrops);
    }
}
}
