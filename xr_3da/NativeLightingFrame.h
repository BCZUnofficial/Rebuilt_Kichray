#pragma once
// Independent SoC R2 frame scheduling. Host operations are synchronous native
// services; no legacy renderer, graphics command interception, or capture queue.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace native_lighting
{
enum class FrameOp
{
    MarkGeometry, CheckDistortionEmpty, Menu, DistortionOff,
    BuildCameraFrustum, ResetSelectedFrustum, HomEnable, HomRender,
    ScenePrepare, ColorWritesOff, ColorWritesOn,
    WaitPreviousFrame, IssueNextFrameEvent,
    SceneBegin, SceneEnd, Hud, Lods, Details, DisableAnisotropy,
    OcclusionPhase, WallmarkPhase, MarkWallmarks, Wallmarks,
    FlushPreviousShadowVisibility,
    CountVisibleSun, SunNear, SunFar, SunFiltered, SunBlend,
    AccumulatorPhase, HomDisable, Combine,
    DistortionConfigured, PortalFades, Sorted, EnvironmentLast,
    CalcBegin, CalcEnd, WaitBegin, WaitEnd, HbaoThenHud
};
enum class Phase { Normal, Shadow };
enum class MainView { Camera, ZFill };
struct FrameSettings
{
    bool sun_enabled, sun_static, parallel_hom,
        zfill, split_scene, details, wallmarks;
    float sun_r, sun_g, sun_b, gloss_factor;
    bool hbao;
};
inline bool SunEnabled(const FrameSettings& s)
{
    if(!s.sun_enabled)return false;
    const float v=(s.sun_r+s.sun_g+s.sun_b)/3.f;
    const float spec=s.gloss_factor*((v<1)?::powf(v,2.f/3.f):v);
    return (spec>0.0000100f) && !s.sun_static;
}

// Host: MenuRequested(), LevelAndHudReady(), Op(FrameOp), SetPhase(Phase), Priority(normal,special,wallmarks),
// RecordReceivers(bool), BuildZFill(), Main(MainView,bool portals), Graph(priority),
// PrepareLightPackages(), RenderLights(bool pending). BuildZFill must use the
// current view with source projection(FOV,aspect,.1,zfill*environment_far).
// WaitPreviousFrame/IssueNextFrameEvent own the two-slot source event lifecycle.
// FlushPreviousShadowVisibility preserves null entries and per-entry catch/log.
template<class Host> void RenderFrame(const FrameSettings& s,Host& h)
{
    h.Op(FrameOp::MarkGeometry);
    h.Op(FrameOp::CheckDistortionEmpty);
    if(h.MenuRequested()){h.Op(FrameOp::Menu);return;}
    if(!h.LevelAndHudReady())return;
    h.Op(FrameOp::DistortionOff);
    const bool sun=SunEnabled(s);
    h.Op(FrameOp::BuildCameraFrustum);
    h.Op(FrameOp::ResetSelectedFrustum);
    if(!s.parallel_hom){h.Op(FrameOp::HomEnable);h.Op(FrameOp::HomRender);}
    if(s.zfill)
    {
        h.Op(FrameOp::CalcBegin);
        h.BuildZFill();
        h.Priority(true,false,false);h.RecordReceivers(false);
        h.SetPhase(Phase::Shadow);h.Main(MainView::ZFill,false);
        h.Priority(true,false,false);
        h.Op(FrameOp::CalcEnd);
        h.Op(FrameOp::ScenePrepare);h.Op(FrameOp::ColorWritesOff);
        h.Graph(0);h.Op(FrameOp::ColorWritesOn);
    }
    else h.Op(FrameOp::ScenePrepare);
    h.Op(FrameOp::WaitBegin);h.Op(FrameOp::WaitPreviousFrame);h.Op(FrameOp::WaitEnd);
    h.Op(FrameOp::IssueNextFrameEvent);
    h.Op(FrameOp::CalcBegin);
    h.Priority(true,false,true);h.RecordReceivers(sun);
    h.SetPhase(Phase::Normal);h.Main(MainView::Camera,true);
    h.RecordReceivers(false);h.Priority(true,false,false);
    h.Op(FrameOp::CalcEnd);
    h.Op(FrameOp::SceneBegin);
    const auto finish_geometry = [&]() {
        h.Op(FrameOp::Lods);
        if(s.details)h.Op(FrameOp::Details);
        if(s.hbao)h.Op(FrameOp::HbaoThenHud);
        h.Op(FrameOp::SceneEnd);
    };
    if(!s.split_scene)
    {
        if(!s.hbao)h.Op(FrameOp::Hud);
        h.Graph(0);
        finish_geometry();
    }
    else {h.Graph(0);h.Op(FrameOp::DisableAnisotropy);}
    h.Op(FrameOp::OcclusionPhase);h.PrepareLightPackages();
    if(s.split_scene)
    {
        h.Op(FrameOp::SceneBegin);
        if(!s.hbao)h.Op(FrameOp::Hud);
        finish_geometry();
    }
    if(s.wallmarks)
    {
        h.Op(FrameOp::WallmarkPhase);h.Op(FrameOp::MarkWallmarks);
        h.Op(FrameOp::Wallmarks);
    }
    h.Op(FrameOp::FlushPreviousShadowVisibility);
    if(sun)
    {
        h.Op(FrameOp::CountVisibleSun);h.Op(FrameOp::SunNear);
        h.Op(FrameOp::SunFar);h.Op(FrameOp::SunFiltered);h.Op(FrameOp::SunBlend);
    }
    h.Op(FrameOp::AccumulatorPhase);h.Op(FrameOp::HomDisable);
    h.RenderLights(false);h.RenderLights(true);
    h.Op(FrameOp::Combine);h.Op(FrameOp::CheckDistortionEmpty);
}

template<class Host> void RenderForward(Host& h)
{
    h.Op(FrameOp::CheckDistortionEmpty);h.Op(FrameOp::DistortionConfigured);
    h.Priority(false,true,false);h.SetPhase(Phase::Normal);
    h.Main(MainView::Camera,false);h.Graph(1);
    h.Op(FrameOp::PortalFades);h.Op(FrameOp::Sorted);
    h.Op(FrameOp::EnvironmentLast);h.Op(FrameOp::DistortionOff);
}

template<class Lights,class Host> void FlushPreviousShadows(Lights& lights,Host& h)
{
    for(std::size_t i=0;i<lights.size();++i)
    {
        if(!lights[i])continue;
        try{h.FlushShadowVisibility(lights[i]);}
        catch(...){h.ShadowFlushFailed(i,lights[i]);}
    }
    lights.clear();
}

// Package owns v_point/v_spot/v_shadowed and source sort()/clear(). Light records
// expose vis.pending, vis.query_order, range. Prepare is called round-robin,
// even when a light has a retained visible/non-pending result.
template<class Package,class Host> void PreparePackages(const Package& input,
    Package& normal,Package& pending,Host& h)
{
    normal.clear();pending.clear();
    h.LightCounts(input.v_shadowed.size(),input.v_point.size()+input.v_spot.size());
    std::size_t count=0;
    count=std::max(count,input.v_point.size());
    count=std::max(count,input.v_spot.size());
    count=std::max(count,input.v_shadowed.size());
    for(std::size_t i=0;i<count;++i)
    {
        if(i<input.v_point.size())
        {auto* l=input.v_point[i];h.Prepare(l);(l->vis.pending?pending:normal).v_point.push_back(l);}
        if(i<input.v_spot.size())
        {auto* l=input.v_spot[i];h.Prepare(l);(l->vis.pending?pending:normal).v_spot.push_back(l);}
        if(i<input.v_shadowed.size())
        {auto* l=input.v_shadowed[i];h.Prepare(l);(l->vis.pending?pending:normal).v_shadowed.push_back(l);}
    }
    normal.sort();pending.sort();
}
}
