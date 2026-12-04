#include "stdafx.h"
#include "NativeWorldCombinePass.h"
#include "NativeWorldScene.h"
#include "NativeWorldLightPasses.h"
#include "NativeLevelWaterViewDX11.h"
#include "NativePlanarMetrics.h"
#include "NativePlanarHistory.h"
#include "NativeWaterPlanarDX11.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeWorldGlobalsDX11.h"
#include "EnvironmentRenderNative.h"
#include "NativeEnvironmentGPU.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "Environment.h"
#include "NativeLensWeather.h"
#include "xr_object.h"
#include "xr_ioconsole.h"
#include "xr_ioc_cmd.h"
#include "xrRender/xrRender_console.h"
#include "NativeWaterStepDispatch.h"
extern float ps_r2_gloss_factor;
namespace {
void Rows(float (&out)[16],const Fmatrix& m){for(u32 r=0;r<4;++r)for(u32 c=0;c<4;++c)out[r*4+c]=m.m[c][r];}
void Color(float (&out)[3],const Fvector& v){out[0]=v.x;out[1]=v.y;out[2]=v.z;}
}
struct NativeWorldCombinePass::Impl
{
    NativeWorldScene& scene;NativeWorldLightPasses& lights;NativeRenderResourcesDX11& core;
    NativeWorldCombineDX11 gpu;NativeWorldGlobalsDX11 globals;NativeTextureDX11* tonemap=nullptr;
    NativeDeviceDX11& device;
    NativeWaterPlanarDX11 planar;
    native_water::PlanarHistory history;
    NativePlanarMetrics metrics;
    ID3D11Buffer* planar_projection=nullptr;
    bool planar_ready=false;
    const bool planar_off=strstr(Core.Params,"-r4_planar_off")!=nullptr;
    const bool planar_reference=strstr(Core.Params,"-r4_planar_everyframe")!=nullptr;
    const bool profile=strstr(Core.Params,"-r4_planar_profile")!=nullptr;
    native_rain::LensDrops lens;
    NativeHudRainHistory hud_rain;
    collide::ray_cache camera_roof_cache;
    CObject* rain_view_owner = nullptr;
    u32 rain_frame = u32(-1);
    bool camera_exposed = false;
    Impl(NativeWorldScene& s,NativeWorldLightPasses& l,NativeDeviceDX11& d,NativeRenderResourcesDX11& c)
        :scene(s),lights(l),core(c),gpu(d,s.DrawContext().GPU(),s.DrawContext().VertexStream()),device(d),planar(s,d,c){}
    ~Impl(){ ReleasePlanarConstants(); }
    void ReleasePlanarConstants() {
        if(planar_projection) { planar_projection->Release(); planar_projection=nullptr; }
        planar_ready=false;
        history.Reset(); metrics.Reset();
    }
    void BindPlanar(bool enabled) {
        auto* ctx=device.BorrowedView().context;
        if(!ctx) return;
        auto* srv=enabled && planar_ready ? planar.View() : nullptr;
        auto* cb=srv ? planar_projection : nullptr;
        ctx->PSSetShaderResources(16,1,&srv);
        ctx->PSSetConstantBuffers(7,1,&cb);
    }
    void UpdatePlanar(bool reflections) {
        const auto v=device.BorrowedView();
        if(!v.context || !v.device) { history.Reset(); planar_ready=false; return; }
        LARGE_INTEGER start={};
        if(profile) { metrics.Poll(v.context); QueryPerformanceCounter(&start); }
        native_water::PlanarFrame f={};
        const char* mode="skip";
        if(!reflections || planar_off || !g_pGameLevel || !g_pGameLevel->bReady ||
            !lights.VisiblePlanarWater(f.planeY,f.nearestWater)) {
            history.Reset(); planar_ready=false;
        } else {
            const auto& env=g_pGamePersistent->Environment().CurrentEnv;
            f.frame=Device.dwFrame; f.time=Device.fTimeGlobal;
            f.width=(v.width+1)/2; f.height=(v.height+1)/2;
            f.eye=Device.vCameraPosition; f.forward=Device.vCameraDirection; f.up=Device.vCameraTop;
            f.projX=Device.mProject._11; f.projY=Device.mProject._22;
            f.sun=env.sun_dir; f.sunColor=env.sun_color; f.ambient=env.ambient;
            f.hemi.set(env.hemi_color.x,env.hemi_color.y,env.hemi_color.z);
            f.rain=env.rain_density; f.wind=env.wind_velocity;
            mode="reuse";
            if(history.NeedsCapture(f,planar_reference)) {
                mode="capture";
                Fmatrix reflection; reflection.identity(); reflection._22=-1.f; reflection._42=2.f*f.planeY;
                Fmatrix vp; vp.mul(Device.mFullTransform,reflection);
                if(profile) metrics.Begin(v,f.frame);
                planar_ready=planar.Capture(vp,f.planeY,f.width,f.height);
                if(profile) metrics.End(v.context);
                if(planar_ready && !planar_projection) {
                    D3D11_BUFFER_DESC desc={};
                    desc.ByteWidth=80; desc.Usage=D3D11_USAGE_DEFAULT; desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                    planar_ready=SUCCEEDED(v.device->CreateBuffer(&desc,nullptr,&planar_projection));
                }
                if(planar_ready) {
                    struct {float matrix[16]; float params[4];} data={};
                    Rows(data.matrix,vp); data.params[0]=f.planeY; data.params[1]=1.f;
                    v.context->UpdateSubresource(planar_projection,0,nullptr,&data,0,0);
                    history.Commit(f);
                } else { mode="failed"; history.Reset(); }
            }
        }
        if(profile) {
            LARGE_INTEGER end; QueryPerformanceCounter(&end);
            Msg("* [r4-planar] frame=%u mode=%s cpu_ms=%.4f",Device.dwFrame,mode,
                1000.*double(end.QuadPart-start.QuadPart)/double(CPU::qpc_freq));
        }
    }
    void Check(HRESULT hr){R_ASSERT2(SUCCEEDED(hr),gpu.LastDiagnostic());}
    bool LevelWaterInView() const
    {
        const auto grid=lights.BorrowedLevelWater();
        if(!grid.triangles || grid.inverse_cell<=0.f) return false;
        const float bounds[]={grid.x,grid.min_y-.1f,grid.z,
            grid.x+grid.width/grid.inverse_cell,grid.max_y+.1f,grid.z+grid.height/grid.inverse_cell};
        u32 planes=::Render->ViewBase.getMask();
        return ::Render->ViewBase.testAABB(bounds,planes)!=fcvNone;
    }
    void Invalidate(){core.InvalidateBindings();scene.DrawContext().GPU().InvalidateBindings();}
    void ResetCameraRain()
    {
        hud_rain = NativeHudRainHistory{};
        camera_roof_cache = collide::ray_cache();
        camera_exposed = false;
        rain_view_owner = nullptr;
        rain_frame = u32(-1);
        scene.DrawContext().CameraRain(hud_rain.samples, 0.f);
    }
    void PrepareCameraRain()
    {
        if (!NativeWetSurfacesEnabled() || !g_pGamePersistent || !g_pGameLevel ||
            !g_pGameLevel->bReady || Device.dwPrecacheFrame)
        {
            if (hud_rain.started) ResetCameraRain();
            return;
        }
        if (Device.Paused() || rain_frame == Device.dwFrame) return;
        CObject* view_entity = g_pGameLevel->CurrentViewEntity();
        CObject* owner = view_entity ? view_entity->H_Root() : nullptr;
        if (owner != rain_view_owner) ResetCameraRain();
        rain_view_owner = owner;
        auto& env = g_pGamePersistent->Environment();
        camera_exposed = false;
        if (env.CurrentEnv.rain_density >= .001f)
        {
            // HUD impacts and lens drops use the same camera-space shelter
            // sample. Aim pitch affects lens spawn rate only.
            const Fvector& eye = Device.vCameraPosition;
            const float range = _max(4.f, g_pGameLevel->ObjectSpace.GetBoundingVolume().max.y - eye.y + 4.f);
            Fvector up; up.set(0.f, 1.f, 0.f);
            camera_exposed = !g_pGameLevel->ObjectSpace.RayTest(eye, up, range,
                collide::rqtBoth, &camera_roof_cache, view_entity);
        }
        const double tick = static_cast<double>(Device.fTimeGlobal) * 24.0;
        if (!(tick >= 0.0 && tick < 4294967296.0))
        {
            ResetCameraRain();
            return;
        }
        hud_rain.Record(static_cast<u32>(tick), camera_exposed, rain_frame + 1u == Device.dwFrame);
        rain_frame = Device.dwFrame;
        float owner_film = 0.f;
        if (owner && owner->ID() != u16(-1) && owner->Ready() && !owner->getDestroy() && owner->Visual())
            owner_film = 1.f + env.ObjectSurfaceWetness(*owner);
        scene.DrawContext().CameraRain(hud_rain.samples, owner_film);
    }
    unsigned UpdateLens(bool menu)
    {
        const bool cameraRain=NativeWetSurfacesEnabled();
        if(!cameraRain) {
            lens.ClearRain();
            if(!lens.Count()) return 0;
        }
        if(menu || !g_pGameLevel || !g_pGameLevel->bReady || Device.dwPrecacheFrame)
            return 0;
        if(Device.Paused())return lens.Count();
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;
        const float rain=cameraRain ? env.rain_density : 0.f;
        const float exposure = camera_exposed && rain_frame == Device.dwFrame ? 1.f : 0.f;
        // Remember outdoor illumination at impact. It must follow this spot
        // through a turn or doorway, even when the visible sky disappears.
        const native_rain::LensDropLight daylight=NativeLensDaylight(env);
        lens.Update(Device.dwFrame,Device.fTimeDelta,Device.vCameraDirection.y,rain,exposure,daylight);
        return lens.Count();
    }
    NativeWorldCombineDX11::Frame Frame(bool menu)
    {
        const auto& env=g_pGamePersistent->Environment().CurrentEnv;NativeWorldCombineDX11::Frame f;
        f.frame=Device.dwFrame;f.time_delta=Device.fTimeDelta;f.menu_postprocess=menu;f.mip_bias=ps_r2_tf_Mipbias;
        Color(f.ambient,env.ambient);Color(f.sky_color,env.sky_color);Color(f.fog_color,env.fog_color);f.environment_weight=env.weight;
        f.ambient_scale=ps_r2_sun_lumscale_amb;f.hemisphere_scale=ps_r2_sun_lumscale_hemi;
        NativeWorldConstantsDX11 global={};globals.Apply(global);std::copy(global.fog_params,global.fog_params+4,f.fog_parameters);
        auto& sun=scene.Lights().Checked(*scene.Lights().sun_adapted);const float v=(sun.color.r+sun.color.g+sun.color.b)/3.f;
        f.sun_color[0]=sun.color.r;f.sun_color[1]=sun.color.g;f.sun_color[2]=sun.color.b;f.sun_color[3]=ps_r2_gloss_factor*((v<1)?powf(v,2.f/3.f):v);
        Fvector direction;Device.mView.transform_dir(direction,sun.direction);direction.normalize();
        f.sun_direction_eye[0]=direction.x;f.sun_direction_eye[1]=direction.y;f.sun_direction_eye[2]=direction.z;f.sun_direction_eye[3]=0;
        float material[4];scene.DrawContext().CopyMaterial(material);f.material=material[3];
        Fmatrix inverse;inverse.invert(Device.mView);Rows(f.inverse_view,inverse);Rows(f.projection,Device.mProject);Rows(f.view_projection,Device.mFullTransform);
        f.motion_blur=ps_r2_mblur;f.antialias=ps_r2_ls_flags.test(R2FLAG_AA)!=FALSE;
        f.fast_bloom=ps_r2_ls_flags.test(R2FLAG_FASTBLOOM)!=FALSE;f.tonemap=ps_r2_ls_flags.test(R2FLAG_TONEMAP)!=FALSE;
        Color(f.aa_barrier,ps_r2_aa_barier);Color(f.aa_weights,ps_r2_aa_weight);f.aa_kernel=ps_r2_aa_kernel;
        f.bloom_threshold=ps_r2_ls_bloom_threshold;f.bloom_speed=ps_r2_ls_bloom_speed;f.bloom_kernel_b=ps_r2_ls_bloom_kernel_b;
        f.bloom_kernel_g=ps_r2_ls_bloom_kernel_g;f.bloom_kernel_scale=ps_r2_ls_bloom_kernel_scale;
        f.tonemap_adaptation=ps_r2_tonemap_adaptation;f.tonemap_amount=ps_r2_tonemap_amount;
        f.tonemap_middlegray=ps_r2_tonemap_middlegray;f.tonemap_low_luminance=ps_r2_tonemap_low_lum;return f;
    }
};
NativeWorldCombinePass::NativeWorldCombinePass(NativeWorldScene& s,NativeWorldLightPasses& l,NativeDeviceDX11& d,NativeRenderResourcesDX11& c):impl_(new Impl(s,l,d,c)){}
NativeWorldCombinePass::~NativeWorldCombinePass(){Abort();impl_->core.ReleaseTexture(impl_->tonemap);delete impl_;}
void NativeWorldCombinePass::Create(const NativeWorldCombineDX11::Options& options)
{impl_->Check(impl_->gpu.Initialize(options));impl_->Check(impl_->gpu.Resize(Device.dwWidth,Device.dwHeight));impl_->tonemap=impl_->core.AcquireTexture("$user$tonemap");}
void NativeWorldCombinePass::Abort()
{if(impl_->tonemap)impl_->core.SetTextureView(*impl_->tonemap,nullptr);impl_->gpu.Abort();impl_->Invalidate();}
void NativeWorldCombinePass::BeforeLevelUnload()
{
    native_water::ClearSteps();
    native_water::WaterImpacts().Clear();
    impl_->BindPlanar(false); impl_->planar.Unload(); impl_->ReleasePlanarConstants();
    impl_->lens.Reset();
    impl_->ResetCameraRain();
    Abort();
    impl_->gpu.ReleaseHbaoTargets();
}
ID3D11RenderTargetView* NativeWorldCombinePass::PrepareHbao()
{
    const HRESULT hr = impl_->gpu.PrepareHbao(Device.dwFrame, Device.mProject.m, NativeHbaoRadius(), NativeHbaoIntensity());
    impl_->Check(hr);
    if (hr != S_OK) return nullptr;
    impl_->Invalidate();
    return impl_->gpu.BorrowedViews().hbao_target;
}
void NativeWorldCombinePass::PrepareLevelWater(){
    if(!impl_->planar_off && NativeWaterReflectionsEnabled() && impl_->lights.BorrowedLevelWater().triangles)
        impl_->planar.PrepareLevel();
}
void NativeWorldCombinePass::PrepareCameraRain(){impl_->PrepareCameraRain();}
void NativeWorldCombinePass::ResetBegin(){
    native_water::ClearSteps();native_water::WaterImpacts().Clear();impl_->lens.Reset();
    impl_->BindPlanar(false);impl_->planar.Reset();impl_->ReleasePlanarConstants();impl_->ResetCameraRain();Abort();impl_->gpu.ReleaseTargets();
}
void NativeWorldCombinePass::ResetEnd(){impl_->Check(impl_->gpu.Resize(Device.dwWidth,Device.dwHeight));}
void NativeWorldCombinePass::Render(INativeWorldCombineConsumers& consumers,bool menu)
{
    auto& p=*impl_;
    native_water::DispatchSteps(p.scene,p.lights,p.lens,menu);
    const auto g=p.scene.DrawContext().GPU().BorrowedTargets();const auto l=p.lights.GPU().BorrowedTargets();
    NativeWorldCombineDX11::Inputs input;input.position=g.position;input.normal=g.normal;input.albedo=g.albedo;input.depth_stencil=g.depth_target;
    input.accumulator=l.accumulator;input.material=l.material_lut;
    if(!menu)input.puddle_layer=p.lights.BorrowedPuddleLayer();
    auto& environment=g_pGamePersistent->Environment();auto& mixer=NativeEnvironmentMixer(environment.CurrentEnv);
    if(!menu)for(u32 i=0;i<2;++i){auto* texture=mixer.SkyEnvironment(i);R_ASSERT(texture);p.core.PrepareTexture(*texture,Device.dwTimeContinual);input.environment[i]=p.core.TextureView(*texture);}
    auto frame=p.Frame(menu);
    input.opaque_depth=g.depth;
    frame.water_reflections=!menu && NativeWaterReflectionsEnabled() &&
        (input.puddle_layer || p.LevelWaterInView());
    p.UpdatePlanar(frame.water_reflections);
    p.Check(p.gpu.Begin(frame,input));p.core.SetTextureView(*p.tonemap,p.gpu.BorrowedViews().tonemap_current);
    p.Invalidate();
    {
        NativeEnvironmentStateScopeDX11 sky_state(false, true);
        environment.RenderSky();
    }
    p.lights.OptimizeCombineStencil();p.Check(p.gpu.Deferred());
    p.Check(p.gpu.BindForward());p.Invalidate();environment.RenderClouds();
    if(p.planar_ready) p.BindPlanar(true);
    consumers.Forward();
    if(p.planar_ready) p.BindPlanar(false);
    if(!menu){const auto views=p.gpu.BorrowedViews();p.lights.CompositeSunShafts(Device.dwFrame,views.tonemap_current,views.low_target);}
    consumers.LowUI();
    p.Check(p.gpu.Bloom());
    const bool distortion=consumers.DistortionEnabled()&&(!consumers.DistortionEmpty()||menu);
    if(distortion){p.Check(p.gpu.BindDistortion());p.Invalidate();consumers.Distortion();consumers.DistortionUI();}
    const bool requested=consumers.ComplexPPRequested();const bool complex=requested&&!menu;
    const unsigned drop_count=p.UpdateLens(menu);
    p.Check(p.gpu.Final(consumers.FinalTarget(complex),p.lens.Sprites(),p.lens.Lights(),drop_count));
    p.Invalidate();consumers.Flares();if(complex)consumers.ComplexPP();
    p.Check(p.gpu.End());p.core.SetTextureView(*p.tonemap,nullptr);p.Invalidate();
}
NativeWorldCombineDX11& NativeWorldCombinePass::GPU(){return impl_->gpu;}
