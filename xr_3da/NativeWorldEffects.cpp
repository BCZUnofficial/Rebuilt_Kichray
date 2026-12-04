#include "stdafx.h"
#include "NativeWorldEffects.h"
#include "NativeWorldScene.h"
#include "NativeWorldSurfacePasses.h"
#include "NativeWorldPostProcessPass.h"
#include "NativeDeviceDX11.h"
#include "IGame_Persistent.h"
#include "Environment.h"

NativeWorldEffects::NativeWorldEffects(NativeWorldScene& s,NativeDeviceDX11& d):scene_(s),device_(d){}
void NativeWorldEffects::Forward(){scene_.SurfacePasses().Forward(DistortionEnabled());}
void NativeWorldEffects::LowUI(){R_ASSERT(g_pGamePersistent);g_pGamePersistent->OnRenderPPUI_main();}
bool NativeWorldEffects::DistortionEnabled()const{return strstr(Core.Params,"-nodistort")==nullptr;}
bool NativeWorldEffects::DistortionEmpty()const{return scene_.Host().QueueSize(native_scene::Distortion)==0;}
void NativeWorldEffects::Distortion(){scene_.SurfacePasses().Distortion();}
void NativeWorldEffects::DistortionUI(){R_ASSERT(g_pGamePersistent);g_pGamePersistent->OnRenderPPUI_PP();}
bool NativeWorldEffects::ComplexPPRequested()const{return scene_.PostProcess().Needed();}
ID3D11RenderTargetView* NativeWorldEffects::FinalTarget(bool complex)
{
    // R2 reuses rt_Color: final albedo target, including the full-FP16 profile.
    // Transfer mode uses its final RGBA8 color, never the temporary MRT surface.
    return complex?scene_.DrawContext().GPU().BorrowedTargets().albedo_target:device_.BorrowedView().color;
}
void NativeWorldEffects::Flares(){R_ASSERT(g_pGamePersistent);g_pGamePersistent->Environment().RenderFlares();}
void NativeWorldEffects::ComplexPP()
{
    const auto d=device_.BorrowedView();const auto g=scene_.DrawContext().GPU().BorrowedTargets();
    scene_.PostProcess().Render(g.albedo,d.color,d.depth);
}
