#include "stdafx.h"
#include "FrameTaskBarrier.h"
#include "NativeWorldDetailsPass.h"
#include "NativeWorldScene.h"
#include "NativeDetailRenderDX11.h"
#include "NativeWorldGlobalsDX11.h"
#include "NativeModelDrawSource.h"
#include "IGame_Level.h"
#include "IGame_Persistent.h"
#include "Environment.h"
#include "xrRender/xrRender_console.h"

struct NativeWorldDetailsPass::Impl final:INativeDetailHost,INativeDetailFrameDX11
{
    NativeWorldScene& scene;
    NativeWorldGlobalsDX11 globals;
    NativeWorldDetailsDX11 gpu;
    NativeDetailRenderDX11 render;
    NativeDetailManager* manager;
    bool alive=false,loaded=false;
    Impl(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& r,const NativeDetailSourceCaps& caps)
        :scene(s),gpu(d,r,s.DrawContext().GPU()),render(gpu,s.Materials(),*this),
         manager(new NativeDetailManager(*this,render,caps)){}
    ~Impl(){R_ASSERT(!loaded);delete manager;}
    bool Alive(const NativeDetailManager& value)const override{return alive&&manager==&value;}
    bool Enabled()const override{return psDeviceFlags.is(rsDetails)!=FALSE;}
    u32 Frame()const override{return Device.dwFrame;}
    const Fvector& Camera()const override{return Device.vCameraPosition;}
    Fmatrix& FullTransform()override{return Device.mFullTransform;}
    float ProjectionPixels(Fvector& cameraDirection)const override
    {
        // HUD rendering temporarily replaces mProject and mFullTransform on the
        // render thread. The camera's world FOV and direction stay available.
        cameraDirection=Device.vCameraDirection;
        return .5f*_max(Device.dwWidth*Device.fASPECT,float(Device.dwHeight))/tanf(deg2rad(Device.fFOV)*.5f);
    }
    float DiscardSSA()const override{return scene.Host().Thresholds().visuals.discard;}
    float Density()const override{return ps_r__Detail_density;}
    float WindStrength()const override{return g_pGamePersistent->Environment().wind_strength_factor;}
    float Setting(const char* key)const override{return pSettings->r_float("details",key);}
    int Random(int minimum,int maximum)override{return ::Random.randI(minimum,maximum);}
    bool Visible(vis_data& value)override{return scene.Level().HOM().visible(value)!=FALSE;}
    const CDB::MODEL* CollisionModel()const override{return g_pGameLevel->ObjectSpace.GetStaticModel();}
    const CDB::TRI* CollisionTris()const override{return g_pGameLevel->ObjectSpace.GetStaticTris();}
    const Fvector* CollisionVertices()const override{return g_pGameLevel->ObjectSpace.GetStaticVerts();}
    void Begin(Timer timer)override
    {
        switch(timer){
        case Cache:Device.Statistic->RenderDUMP_DT_Cache.Begin();break;
        case Visibility:Device.Statistic->RenderDUMP_DT_VIS.Begin();break;
        case Rendering:Device.Statistic->RenderDUMP_DT_Render.Begin();break;
        }
    }
    void End(Timer timer)override
    {
        switch(timer){
        case Cache:Device.Statistic->RenderDUMP_DT_Cache.End();break;
        case Visibility:Device.Statistic->RenderDUMP_DT_VIS.End();break;
        case Rendering:Device.Statistic->RenderDUMP_DT_Render.End();break;
        }
    }
    void Frame(NativeWorldDetailsDX11::Frame& frame,float& time,float& anisotropy,float& ambient)override
    {
        auto& draw=scene.DrawContext();R_ASSERT(draw.Active());scene.WorldIdentity();
        Fmatrix view,projection;draw.CopyTransforms(view,projection);
        globals.Apply(frame.constants);NativeModelMatrices(Fidentity,view,projection,frame.constants);
        draw.CopyMaterial(frame.constants.material);
        frame.continual_time=Device.dwTimeContinual;frame.mip_bias=ps_r2_tf_Mipbias;
        if(draw.ShadowActive()){
            const auto& p=draw.ShadowTarget();
            for(u32 i=0;i<3;++i)frame.target.colors[i]=p.colors[i];frame.target.depth=p.depth;
            frame.target.target_width=p.target_width;frame.target.target_height=p.target_height;
            frame.target.x=p.x;frame.target.y=p.y;frame.target.width=p.width;frame.target.height=p.height;
            frame.target.color_write_mask=p.color_write_mask;frame.target.shadow=true;frame.anisotropy=1;
            frame.target.near_sun_pcf_bias=p.near_sun_pcf_bias;
        }else{
            const auto p=draw.GPU().BorrowedTargets();
            for(u32 i=0;i<4;++i)frame.target.colors[i]=draw.GPU().BorrowedSceneColorTarget(i);
            frame.target.depth=p.depth_target;frame.target.target_width=frame.target.width=p.width;
            frame.target.target_height=frame.target.height=p.height;frame.anisotropy=ps_r__tf_Anisotropic;
        }
        time=Device.fTimeGlobal;anisotropy=ps_r__Detail_l_aniso;ambient=ps_r__Detail_l_ambient;
    }
    void ApplyMaterial(const NativeWorldMaterialSet::PassRecord& pass,float (&material)[4])override
    {
        auto& draw=scene.DrawContext();float previous[4];draw.CopyMaterial(previous);
        draw.LightMaterial(pass,previous[0],previous[1]);draw.CopyMaterial(material);
    }
    void StopParallel()
    {
        WaitForFrameTasks();
        Device.remove_from_seq_parallel(fastdelegate::FastDelegate0<>(manager,&NativeDetailManager::MT_CALC));
    }
};
NativeWorldDetailsPass::NativeWorldDetailsPass(NativeWorldScene& s,NativeDeviceDX11& d,NativeRenderResourcesDX11& r,const NativeDetailSourceCaps& caps)
    :impl_(new Impl(s,d,r,caps)){}
NativeWorldDetailsPass::~NativeWorldDetailsPass(){Unload();delete impl_;}
void NativeWorldDetailsPass::Load(){R_ASSERT(!impl_->loaded);impl_->manager->Load();impl_->loaded=true;impl_->alive=true;}
void NativeWorldDetailsPass::Unload()
{
    StopParallel();if(!impl_->loaded)return;impl_->alive=false;
    impl_->manager->Unload();impl_->loaded=false;
}
void NativeWorldDetailsPass::Schedule()
{
    if(impl_->alive)Device.seqParallel.insert(Device.seqParallel.begin(),
        fastdelegate::FastDelegate0<>(impl_->manager,&NativeDetailManager::MT_CALC));
}
void NativeWorldDetailsPass::StopParallel(){impl_->StopParallel();}
void NativeWorldDetailsPass::Render(){R_ASSERT(impl_->loaded);impl_->manager->Render();}
NativeDetailManager& NativeWorldDetailsPass::Manager(){return *impl_->manager;}
NativeWorldDetailsDX11& NativeWorldDetailsPass::GPU(){return impl_->gpu;}
