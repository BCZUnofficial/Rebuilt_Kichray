#include "stdafx.h"
#include "NativeWorldSurfacePasses.h"
#include "NativeWorldScene.h"
#include "NativeWorldLightPasses.h"
#include "NativeEnvironmentGPU.h"
#include "NativeWorldCombinePass.h"
#include "NativeWorldPortalDrawDX11.h"
#include "NativeWorldGlobalsDX11.h"
#include "NativeModelDrawSource.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"
#include "NativeLightingFrame.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include "xrRender/xrRender_console.h"

struct NativeWorldSurfacePasses::Impl
{
    NativeWorldScene& scene;NativeWorldLightPasses& lights;NativeWorldCombinePass& combine;
    NativeWorldPortalDrawDX11 portal;NativeWorldGlobalsDX11 globals;
    bool distortion_configured=false;
    Impl(NativeWorldScene& s,NativeWorldLightPasses& l,NativeWorldCombinePass& c)
        :scene(s),lights(l),combine(c),portal(s.DrawContext().GPU(),s.DrawContext().VertexStream()){}
    NativeWorldGeometryDX11::SurfacePass Target(NativeWorldSurfacePhaseDX11 phase)
    {
        const auto g=scene.DrawContext().GPU().BorrowedTargets();NativeWorldGeometryDX11::SurfacePass p;
        p.phase=phase;p.depth=g.depth_target;p.target_width=p.width=g.width;p.target_height=p.height=g.height;
        if(phase==NativeWorldSurfacePhaseDX11::Emissive){p.colors[0]=lights.GPU().BorrowedTargets().accumulator_target;
            p.stencil.enabled=true;p.stencil.function=8;p.stencil.reference=1;p.stencil.read_mask=255;p.stencil.write_mask=255;p.stencil.pass=3;}
        else{const auto c=combine.GPU().BorrowedViews();p.colors[0]=phase==NativeWorldSurfacePhaseDX11::Forward?c.low_target:c.high_target;}
        return p;
    }
    void Begin(NativeWorldSurfacePhaseDX11 phase){scene.DrawContext().BeginSurface(Target(phase),Device.mView,Device.mProject);}
    void PortalFades()
    {
        auto& traverser=scene.Host().Portals();if(traverser.f_portals.empty())return;
        xr_vector<native_scene_visibility::FadeVertex> vertices;
        traverser.BuildFades(g_pGamePersistent->Environment().CurrentEnv.ambient,vertices);
        static_assert(sizeof(native_scene_visibility::FadeVertex)==16,"source FVF::L stride");
        scene.WorldIdentity();NativeWorldConstantsDX11 constants={};globals.Apply(constants);
        NativeModelMatrices(Fidentity,Device.mView,Device.mProject,constants);
        const HRESULT hr=portal.Draw(vertices.data(),u32(vertices.size()),constants,Target(NativeWorldSurfacePhaseDX11::Forward),ps_r2_tf_Mipbias);
        R_ASSERT2(SUCCEEDED(hr),portal.LastDiagnostic());
        auto& statistics=NativeStatisticsDX11();++statistics.calls;statistics.verts+=u32(vertices.size());statistics.polys+=u32(vertices.size()/3);
    }
    void Op(native_lighting::FrameOp op)
    {
        using O=native_lighting::FrameOp;
        switch(op){
        case O::CheckDistortionEmpty:R_ASSERT(scene.Host().QueueSize(native_scene::Distortion)==0);break;
        case O::DistortionConfigured:scene.Host().SetDistortion(distortion_configured);break;
        case O::PortalFades:PortalFades();break;
        case O::Sorted:Begin(NativeWorldSurfacePhaseDX11::Forward);scene.Host().RenderQueue(native_scene::Sorted);scene.DrawContext().EndSurface();break;
        case O::EnvironmentLast:
        {
            auto& geometry=scene.DrawContext().GPU();
            const auto g=geometry.BorrowedTargets();
            NativeRainImpactSurfaceScopeDX11 receivers(g.position,g.albedo,lights.BorrowedPuddleLayer(),
                lights.BorrowedLevelWater(),geometry.BorrowedWaterRainView());
            g_pGamePersistent->Environment().RenderLast();
            scene.DrawContext().GPU().InvalidateBindings();
            break;
        }
        case O::DistortionOff:scene.Host().SetDistortion(false);break;
        default:FATAL("Unexpected source forward operation");
        }
    }
    bool normal=true,p0=false,p1=true;
    void Priority(bool a,bool b,bool wallmarks){p0=a;p1=b;scene.ConfigurePhase(normal,a,b,wallmarks);}
    void SetPhase(native_lighting::Phase phase){normal=phase==native_lighting::Phase::Normal;scene.ConfigurePhase(normal,p0,p1,false);}
    void Main(native_lighting::MainView view,bool portals){R_ASSERT(view==native_lighting::MainView::Camera);scene.Host().Main(Device.mFullTransform,portals);}
    void Graph(u32 priority){Begin(NativeWorldSurfacePhaseDX11::Forward);scene.Host().RenderGraph(priority);scene.DrawContext().EndSurface();}
};
NativeWorldSurfacePasses::NativeWorldSurfacePasses(NativeWorldScene& s,NativeWorldLightPasses& l,NativeWorldCombinePass& c):impl_(new Impl(s,l,c)){}
NativeWorldSurfacePasses::~NativeWorldSurfacePasses(){delete impl_;}
void NativeWorldSurfacePasses::Create(){const HRESULT hr=impl_->portal.Create();R_ASSERT2(SUCCEEDED(hr),impl_->portal.LastDiagnostic());}
void NativeWorldSurfacePasses::ResetBegin(){impl_->portal.ResetBegin();}
void NativeWorldSurfacePasses::ResetEnd(){const HRESULT hr=impl_->portal.ResetEnd();R_ASSERT2(SUCCEEDED(hr),impl_->portal.LastDiagnostic());}
void NativeWorldSurfacePasses::Emissive(){impl_->Begin(NativeWorldSurfacePhaseDX11::Emissive);impl_->scene.Host().RenderQueue(native_scene::Emissive);impl_->scene.DrawContext().EndSurface();}
void NativeWorldSurfacePasses::Forward(bool distortion)
{
    impl_->distortion_configured=distortion;
    impl_->scene.DrawContext().DrawWaterBubbles();
    native_lighting::RenderForward(*impl_);
}
void NativeWorldSurfacePasses::Distortion(){impl_->Begin(NativeWorldSurfacePhaseDX11::Distortion);impl_->scene.Host().RenderQueue(native_scene::Distortion);impl_->scene.DrawContext().EndSurface();}
