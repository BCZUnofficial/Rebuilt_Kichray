#include "stdafx.h"
#include "NativeWorldWallmarksPass.h"
#include "NativeWallmarks.h"
#include "NativeWorldWallmarkDrawDX11.h"
#include "NativeWorldScene.h"
#include "NativeWorldEffectMaterials.h"
#include "NativeRenderStartup.h"
#include "RenderBackendStatistics.h"
#include "SkeletonCustom.h"
#include "IGame_Level.h"
#include "xrRender/xrRender_console.h"

struct NativeWorldWallmarksPass::Impl final:INativeWallmarkHost,INativeWallmarkRender
{
    NativeWorldScene& scene;
    NativeWorldWallmarkDrawDX11 gpu;
    native_model::VertexBuffer layout;
    NativeWallmarks* manager=nullptr;
    bool phase=false;
    explicit Impl(NativeWorldScene& s):scene(s),gpu(s.DrawContext().GPU(),s.DrawContext().VertexStream())
    {
        static_assert(sizeof(FVF::LIT)==sizeof(NativeWorldWallmarkVertexDX11),"Source wallmark stride");
        static_assert(offsetof(FVF::LIT,p)==0&&offsetof(FVF::LIT,color)==12&&offsetof(FVF::LIT,t)==16,"Source wallmark fields");
        layout.stride=24;
        layout.declaration={{0,0,native_model::VertexType::Float3,0,native_model::Semantic::Position,0},
            {0,12,native_model::VertexType::ColorBGRA8,0,native_model::Semantic::Color,0},
            {0,16,native_model::VertexType::Float2,0,native_model::Semantic::Texcoord,0}};
        manager=new NativeWallmarks(*this,*this);
    }
    ~Impl(){R_ASSERT(!phase);delete manager;}
    void Check(HRESULT result){R_ASSERT2(SUCCEEDED(result),gpu.LastDiagnostic());}
    Fmatrix& View()override{return Device.mView;}
    Fmatrix& Projection()override{return Device.mProject;}
    const Fvector& CameraPosition()const override{return Device.vCameraPosition;}
    const Fvector& CameraDirection()const override{return Device.vCameraDirection;}
    const Fvector& CameraTop()const override{return Device.vCameraTop;}
    float TimeDelta()const override{return Device.fTimeDelta;}
    u32 Frame()const override{return Device.dwFrame;}
    float TTL()const override{return ps_r__WallmarkTTL;}
    float ProjectionShift()const override{return ps_r__WallmarkSHIFT;}
    float ViewShift()const override{return ps_r__WallmarkSHIFT_V;}
    float DiscardSSA()const override{return scene.Host().Thresholds().visuals.discard;}
    bool Enabled()const override{return scene.CollectWallmarks();}
    bool NormalPhase()const override{return !scene.ShadowPhase();}
    bool HUD()const override{return scene.Host().GetHUD();}
    bool SphereVisible(const Fvector& position,float radius)override
    {Fvector source_position=position;return scene.Facade().ViewBase.testSphere_dirty(source_position,radius)!=FALSE;}
    float Random(float minimum,float maximum)override{return ::Random.randF(minimum,maximum);}
    const CDB::MODEL* CollisionModel()const override{return g_pGameLevel->ObjectSpace.GetStaticModel();}
    CDB::TRI* CollisionTris()const override{return g_pGameLevel->ObjectSpace.GetStaticTris();}
    NativeWallmarkMaterialRef SkeletonMaterial(const CSkeletonWallmark& value)override{return value.NativeShader();}
    void AddSkeleton(CKinematics& skeleton,const Fmatrix* matrix,const Fvector& start,const Fvector& direction,
        NativeWallmarkMaterialRef shader,float size)override{skeleton.AddWallmark(matrix,start,direction,shader,size);}
    void BeginStats()override{Device.Statistic->RenderDUMP_WM.Begin();}
    void EndStats()override{Device.Statistic->RenderDUMP_WM.End();}
    u32& StaticCount()override{return Device.Statistic->RenderDUMP_WMS_Count;}
    u32& DynamicCount()override{return Device.Statistic->RenderDUMP_WMD_Count;}
    u32& TriangleCount()override{return Device.Statistic->RenderDUMP_WMT_Count;}
    void RenderLevelWallmarks()override{scene.Host().RenderQueue(native_scene::Wallmark);}
    void Create()override{Check(gpu.Create());}
    void Destroy()override{gpu.Destroy();}
    FVF::LIT* Lock(u32 count,u32& offset)override
    {void* vertices=nullptr;Check(gpu.Lock(count,offset,vertices));return static_cast<FVF::LIT*>(vertices);}
    void Unlock(u32 count)override{Check(gpu.Unlock(count));}
    void Draw(const NativeWallmarkMaterialRef& material,u32 offset,u32 triangles,bool suppress_cull)override
    {
        R_ASSERT(phase&&gpu.BorrowedVertices());NativeWorldDrawDX11 packet={};std::string error;
        const HRESULT ready=scene.DrawContext().PrepareExternal(layout,*gpu.BorrowedVertices(),NativeWorldEffectPass(material),packet,error);
        R_ASSERT2(SUCCEEDED(ready),error.c_str());Check(gpu.Draw(packet,offset,triangles,suppress_cull));
        auto& statistics=NativeStatisticsDX11();++statistics.calls;statistics.verts+=triangles*3;statistics.polys+=triangles;
    }
    void World(const Fmatrix& matrix)override{scene.DrawContext().World(matrix);}
    void View(const Fmatrix& matrix)override{scene.DrawContext().View(matrix);}
    void Projection(const Fmatrix& matrix)override{scene.DrawContext().Projection(matrix);}
    void BeginPhase()
    {
        R_ASSERT(!phase);const auto targets=scene.DrawContext().GPU().BorrowedTargets();
        NativeWorldGeometryDX11::SurfacePass pass;
        pass.phase=NativeWorldSurfacePhaseDX11::Wallmarks;pass.colors[0]=targets.albedo_target;pass.depth=targets.depth_target;
        pass.target_width=pass.width=targets.width;pass.target_height=pass.height=targets.height;pass.color_write_mask=7;
        pass.stencil.enabled=true;pass.stencil.function=4;pass.stencil.reference=1;pass.stencil.read_mask=255;pass.stencil.write_mask=0;
        scene.DrawContext().BeginSurface(pass,Device.mView,Device.mProject);phase=true;
    }
    void Render(){R_ASSERT(phase);manager->Render();scene.DrawContext().EndSurface();phase=false;}
};
NativeWorldWallmarksPass::NativeWorldWallmarksPass(NativeWorldScene& scene):impl_(new Impl(scene)){}
NativeWorldWallmarksPass::~NativeWorldWallmarksPass(){delete impl_;}
NativeWallmarks& NativeWorldWallmarksPass::Manager(){return *impl_->manager;}
void NativeWorldWallmarksPass::Clear(){R_ASSERT(!impl_->phase);impl_->manager->clear();}
void NativeWorldWallmarksPass::ResetBegin(){R_ASSERT(!impl_->phase);impl_->gpu.ResetBegin();}
void NativeWorldWallmarksPass::ResetEnd(){R_ASSERT(!impl_->phase);impl_->Check(impl_->gpu.ResetEnd());}
void NativeWorldWallmarksPass::BeginPhase(){impl_->BeginPhase();}
void NativeWorldWallmarksPass::Render(){impl_->Render();}
