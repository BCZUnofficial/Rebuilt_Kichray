#include "stdafx.h"
#include "NativeWorldFrame.h"
#include "NativeWorldScene.h"
#include "NativeWorldLightPasses.h"
#include "NativeWorldCombinePass.h"
#include "NativeWorldDetailsPass.h"
#include "NativeWorldWallmarksPass.h"
#include "NativeWorldQueriesDX11.h"
#include "NativeLightingFrame.h"
#include "NativeRenderStartup.h"
#include "NativeDeviceDX11.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include "xrRender/xrRender_console.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"

extern ENGINE_API BOOL r2_sun_static;
extern float ps_r2_gloss_factor;

struct NativeWorldFrame::Impl
{
    NativeWorldScene& scene;INativeWorldLightConsumers& light;INativeWorldCombineConsumers& combine;
    bool menu=false,ready=false,normal=true,p0=true,p1=false,capture=false;
    Fmatrix zfill;
    Impl(NativeWorldScene& s,INativeWorldLightConsumers& l,INativeWorldCombineConsumers& c):scene(s),light(l),combine(c){}
    bool MenuRequested()const{return menu;}
    bool LevelAndHudReady()const{return ready;}
    void Phase(){scene.ConfigurePhase(normal,p0,p1,capture);}
    void SetPhase(native_lighting::Phase phase){normal=phase==native_lighting::Phase::Normal;Phase();}
    void Priority(bool a,bool b,bool marks){p0=a;p1=b;capture=marks;Phase();}
    void RecordReceivers(bool enabled){scene.Host().SetRecorder(enabled?scene.LightPasses().BeginSunReceiverCollection():nullptr);}
    void BuildZFill()
    {
        Fmatrix projection;projection.build_projection(deg2rad(Device.fFOV),Device.fASPECT,VIEWPORT_NEAR,
            ps_r2_zfill*g_pGamePersistent->Environment().CurrentEnv.far_plane);
        zfill.mul(projection,Device.mView);
    }
    void Main(native_lighting::MainView view,bool portals)
    {scene.Host().Main(view==native_lighting::MainView::ZFill?zfill:Device.mFullTransform,portals);}
    void Graph(u32 priority){scene.Host().RenderGraph(priority);}
    void PrepareLightPackages(){scene.LightPasses().PreparePackages();}
    void RenderLights(bool pending){scene.LightPasses().RenderLocal(light,pending);}
    void QueryCheck(HRESULT result){R_ASSERT2(SUCCEEDED(result),scene.LightPasses().Queries().LastDiagnostic());}
    void Op(native_lighting::FrameOp operation)
    {
        using O=native_lighting::FrameOp;
        switch(operation){
        case O::MarkGeometry:scene.CollectWallmarks(true);break;
        case O::CheckDistortionEmpty:R_ASSERT(scene.Host().QueueSize(native_scene::Distortion)==0);break;
        case O::Menu:NativeRenderMenu();break;
        case O::DistortionOff:scene.Host().SetDistortion(false);break;
        case O::BuildCameraFrustum:scene.Facade().ViewBase.CreateFromMatrix(Device.mFullTransform,FRUSTUM_P_LRTB+FRUSTUM_P_FAR);break;
        case O::ResetSelectedFrustum:scene.Facade().View=nullptr;break;
        case O::HomEnable:scene.Level().HOM().Enable();break;
        case O::HomRender:scene.Level().HOM().Render(scene.Facade().ViewBase);break;
        case O::CalcBegin:Device.Statistic->RenderCALC.Begin();break;
        case O::CalcEnd:Device.Statistic->RenderCALC.End();break;
        case O::WaitBegin:Device.Statistic->RenderDUMP_Wait_S.Begin();break;
        case O::WaitEnd:Device.Statistic->RenderDUMP_Wait_S.End();break;
        case O::ScenePrepare:scene.PrepareGeometry();break;
        case O::ColorWritesOff:{
            const auto g=scene.DrawContext().GPU().BorrowedTargets();NativeWorldGeometryDX11::ShadowPass pass;
            pass.colors[0]=NativeDevice().BorrowedView().color;pass.depth=g.depth_target;
            pass.target_width=pass.width=g.width;pass.target_height=pass.height=g.height;
            // m_zfill is the CPU culling projection only; RCache still owns the camera projection.
            scene.DrawContext().BeginShadow(pass,Device.mView,Device.mProject);break;}
        case O::ColorWritesOn:scene.DrawContext().EndShadow();break;
        case O::WaitPreviousFrame:scene.LightPasses().WaitPreviousFrame();break;
        case O::IssueNextFrameEvent:QueryCheck(scene.LightPasses().Queries().IssueNextFrameEvent());break;
        case O::SceneBegin:scene.BeginGeometry();break;
        case O::SceneEnd:scene.EndGeometry();break;
        case O::DisableAnisotropy:scene.DrawContext().SuspendGeometry();break;
        case O::Hud:scene.DrawHUD();break;
        case O::HbaoThenHud:{
            // AO needs the wall/floor beneath the weapon. Only visible HUD fragments
            // overwrite the resulting visibility when the normal HUD draw runs.
            auto& geometry = scene.DrawContext().GPU();
            auto* visibility = scene.CombinePass().PrepareHbao();
            if (visibility) geometry.SetHudHbaoTarget(visibility);
            scene.DrawHUD();
            if (visibility) geometry.SetHudHbaoTarget(nullptr);
            break;}
        case O::Lods:scene.DrawLODs();break;
        case O::Details:scene.Details()->Render();break;
        case O::OcclusionPhase:{auto& gpu=scene.LightPasses().GPU();const HRESULT hr=gpu.BeginOcclusionPhase();R_ASSERT2(SUCCEEDED(hr),gpu.LastDiagnostic());break;}
        case O::WallmarkPhase:scene.Wallmarks()->BeginPhase();break;
        case O::MarkWallmarks:scene.CollectWallmarks(false);break;
        case O::Wallmarks:scene.Wallmarks()->Render();break;
        case O::FlushPreviousShadowVisibility:{
            scene.LightPasses().FlushPreviousShadows();
            scene.LightPasses().RenderRain(light);
            auto& geometry=scene.DrawContext().GPU();const HRESULT hr=geometry.ClearRainClassification();
            R_ASSERT2(SUCCEEDED(hr),geometry.LastDiagnostic());break;}
        case O::CountVisibleSun:scene.LightPasses().CountVisibleSun();break;
        case O::SunNear:scene.LightPasses().RenderSun(light,native_sun::Cascade::Near);break;
        case O::SunFar:scene.LightPasses().RenderSun(light,native_sun::Cascade::Far);break;
        case O::SunFiltered:scene.LightPasses().RenderSunFiltered(light);break;
        case O::SunBlend:scene.LightPasses().BlendSun();scene.LightPasses().RenderSunShafts(light);break;
        case O::AccumulatorPhase:scene.LightPasses().BeginAccumulator(light);break;
        case O::HomDisable:scene.Level().HOM().Disable();break;
        case O::Combine:scene.CombinePass().Render(combine,menu);break;
        default:FATAL("Unexpected source main-frame operation");
        }
    }
};
NativeWorldFrame::NativeWorldFrame(NativeWorldScene& s,INativeWorldLightConsumers& l,INativeWorldCombineConsumers& c):impl_(new Impl(s,l,c)){}
NativeWorldFrame::~NativeWorldFrame(){delete impl_;}
void NativeWorldFrame::Render(bool menu,bool ready)
{
    impl_->menu=menu;impl_->ready=ready;native_lighting::FrameSettings settings={};
    // Preserve the source early exits before accessing any level/sun object.
    if(!menu&&ready){
        const auto& sun=impl_->scene.Lights().Checked(*impl_->scene.Lights().sun_adapted);
        settings.sun_enabled=ps_r2_ls_flags.test(R2FLAG_SUN)!=FALSE;settings.sun_static=r2_sun_static!=FALSE;
        settings.sun_r=sun.color.r;settings.sun_g=sun.color.g;settings.sun_b=sun.color.b;settings.gloss_factor=ps_r2_gloss_factor;
        settings.parallel_hom=ps_r2_ls_flags.test(R2FLAG_EXP_MT_CALC)!=FALSE;
        settings.zfill=ps_r2_ls_flags.test(R2FLAG_ZFILL)!=FALSE;settings.split_scene=ps_r2_ls_flags.test(R2FLAG_EXP_SPLIT_SCENE)!=FALSE;
        settings.hbao=NativeHbaoEnabled() && NativeHbaoIntensity()>0.f;
        settings.details=impl_->scene.Details()!=nullptr;settings.wallmarks=impl_->scene.Wallmarks()!=nullptr;
    }
    native_lighting::RenderFrame(settings,*impl_);
}
