#include "stdafx.h"
#include "NativeWorldParticles.h"
#include "NativeWorldPostProcessPass.h"
#include "NativeWorldWallmarksPass.h"
#include "NativeWallmarks.h"
#include "NativeGlow.h"
#include "render.h"
#include "SkeletonCustom.h"
#include "IGame_Persistent.h"
#include "IGame_Level.h"
#include "GameFont.h"
#include "NativeRenderStartup.h"
#include "IDeferredSavePreview.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeWorldScene.h"
#include "NativeShaderCacheDX11.h"
#include <algorithm>
#include <cstdlib>

namespace
{
__declspec(noreturn) void NativeWorldUnavailable(LPCSTR operation)
{
    string256 message;
    sprintf_s(message,sizeof(message),"Native DX11 startup renderer: world operation '%s' is not implemented",operation);
    FATAL(message);
    // A debug handler returning must not turn a missing world path into success.
    std::abort();
}

class NativeStartupTarget : public IRender_Target
{
    native_postprocess_source::Parameters& Controls(){return NativeGeometryScene().PostProcess().Controls();}
public:
    virtual void set_blur(float f){Controls().blur=f;}
    virtual void set_gray(float f){Controls().gray=f;}
    virtual void set_duality_h(float f){Controls().duality_h=_abs(f);}
    virtual void set_duality_v(float f){Controls().duality_v=_abs(f);}
    virtual void set_noise(float f){Controls().noise=f;}
    virtual void set_noise_scale(float f){Controls().noise_scale=f;}
    virtual void set_noise_fps(float f){Controls().noise_fps=_abs(f)+EPS_S;}
    virtual void set_color_base(u32 f){Controls().color_base=f;}
    virtual void set_color_gray(u32 f){Controls().color_gray=f;}
    virtual void set_color_add(u32 f){Controls().color_add=f;}
    virtual u32 get_width(){return Device.dwWidth;}
    virtual u32 get_height(){return Device.dwHeight;}
};

// Keep reuse local to the render owner and to one source-set lifetime.
class ShaderLoadScope
{
    string_path root;
    bool metrics;
    native_shader_cache::ValidationBatch batch;

    static bool Revision(const char* path, const char* root, native_shader_cache::FileRevision& out) {
        string_path normalized;
        strcpy_s(normalized, path);
        std::replace(normalized, normalized + strlen(normalized), '/', '\\');
        const auto* file = FS.exist("$game_shaders$", normalized);
        if (!file) return false;
        const size_t base = strlen(root);
        if (_strnicmp(root, file->name, base) || file->name[base] != '\\') return false;
        out = {file->vfs, file->ptr, file->crc, file->size_real, file->size_compressed, file->modif};
        return true;
    }
    static bool CanReuse() {
        return !strstr(Core.Params, "-no_r4_include_reuse") &&
            !FS.m_Flags.test(CLocatorAPI::flBuildCopy | CLocatorAPI::flEBuildCopy |
                CLocatorAPI::flCacheFiles | CLocatorAPI::flDumpFileActivity);
    }
public:
    ShaderLoadScope()
        : metrics(strstr(Core.Params, "-cache_metrics") != nullptr),
          batch(FS.update_path(root, "$game_shaders$", "r4"), CanReuse() ? Revision : nullptr, metrics) {}
    ~ShaderLoadScope() {
        if (!metrics) return;
        const auto s = batch.Stats();
        Msg("* [r4_include_validation] checks=%u reused=%u metadata_opens=%u hashed_bytes=%I64u ms=%.3f",
            s.checks, s.reused, s.metadataOpens, s.bytesHashed, double(s.ticks) * 1000.0 / double(CPU::qpc_freq));
    }
};

class NativeStartupRenderer : public IRender_interface, public IDeferredSavePreview
{
    NativeStartupTarget target;
    NativeWorldScene* world=nullptr;
public:
    NativeWorldScene& WorldScene(){R_ASSERT(world);return *world;}
    NativeStartupRenderer(){m_skinning=-1;View=0;}
    // SoC content generation, not the graphics API feature level. The native
    // device independently requires DX11 feature level 11.0.
    virtual GenerationLevel get_generation(){return GENERATION_R2;}
    virtual void create(){ShaderLoadScope shaderLoad;NativeStartupCreate();world=new NativeWorldScene(*this,NativeDevice(),NativeResourcesDX11());world->Create();}
    virtual void destroy(){delete world;world=nullptr;NativeStartupDestroy();}
    virtual void reset_begin(){world->ResetBegin();NativeStartupResetBegin();}
    virtual void reset_end(){ShaderLoadScope shaderLoad;NativeStartupResetEnd();world->ResetEnd();}
    virtual void level_Load(IReader* reader){R_ASSERT(reader&&g_pGameLevel);ShaderLoadScope shaderLoad;world->Load(*reader,g_pGameLevel->ObjectSpace.GetStaticModel(),g_pGameLevel->ObjectSpace.GetStaticTris());}
    virtual void level_Unload(){NativeCancelScreenshots();world->Unload();}
    virtual IDirect3DBaseTexture9* texture_load(LPCSTR,u32&){NativeWorldUnavailable("legacy texture_load");}
    virtual HRESULT shader_compile(LPCSTR,LPCSTR,UINT,void*,void*,LPCSTR,LPCSTR,DWORD,void*,void*,void*){NativeWorldUnavailable("legacy shader_compile");}
    virtual void Statistics(CGameFont* font){if(font)font->OutNext("R4 DX11: native world renderer");}
    virtual LPCSTR getShaderPath(){return "r4\\";}
    virtual ref_shader getShader(int){NativeWorldUnavailable("legacy getShader");}
    virtual IRender_Sector* getSector(int id){return world->Level().Portals().getSector(id);}
    virtual IRender_Visual* getVisual(int id){return world->Level().Visual(id);}
    virtual IRender_Sector* detectSector(const Fvector& p){return world->Level().Portals().detectSector(p);}
    virtual IRender_Target* getTarget(){return &target;}
    virtual void set_Transform(Fmatrix* m){world->Host().SetTransform(m);}
    virtual void set_HUD(BOOL b){world->Host().SetHUD(b!=FALSE);}
    virtual BOOL get_HUD(){return world->Host().GetHUD()?TRUE:FALSE;}
    virtual void set_Invisible(BOOL b){world->Host().SetInvisible(b!=FALSE);}
    virtual void flush(){world->DrawOpaque();}
    virtual void set_Object(IRenderable* object){world->Host().SetObject(object);}
    virtual void add_Occluder(Fbox2&){/* Source SoC HOM::occlude is empty. */}
    virtual void add_Visual(IRender_Visual* visual){world->Host().AddVisual(visual);}
    virtual void add_Geometry(IRender_Visual* visual){world->Host().AddGeometry(visual);}
    virtual void add_StaticWallmark(ref_shader&,const Fvector&,float,CDB::TRI*,Fvector*){NativeWorldUnavailable("add_StaticWallmark");}
    virtual void clear_static_wallmarks(){R_ASSERT(world->Wallmarks());world->Wallmarks()->Manager().clear();}
    virtual void add_SkeletonWallmark(intrusive_ptr<CSkeletonWallmark> mark){R_ASSERT(world->Wallmarks());world->Wallmarks()->Manager().AddSkeletonWallmark(mark);}
    virtual void add_SkeletonWallmark(const Fmatrix*,CKinematics*,ref_shader&,const Fvector&,const Fvector&,float){NativeWorldUnavailable("add_SkeletonWallmark(trace)");}
    virtual IBlender* blender_create(CLASS_ID){NativeWorldUnavailable("legacy blender_create");}
    virtual void blender_destroy(IBlender*&){NativeWorldUnavailable("legacy blender_destroy");}
    virtual IRender_ObjectSpecific* ros_create(IRenderable*){return new NativeSceneROS(world->Lights());}
    virtual void ros_destroy(IRender_ObjectSpecific*& p){xr_delete(p);}
    virtual IRender_Light* light_create(){return world->Lights().Create();}
    // IRender_Light's destructor calls this notification. Ownership has already
    // reached destruction; SoC R2 inherits the empty callback here as well.
    virtual void light_destroy(IRender_Light*){}
    virtual IRender_Glow* glow_create(){return xr_new<NativeGlow>();}
    // IRender_Glow's destructor reports destruction here; it already owns delete.
    virtual void glow_destroy(IRender_Glow*){}
    virtual IRender_Visual* model_CreateParticles(LPCSTR name){return world->Particles().CreateVisual(name);}
    virtual IRender_DetailModel* model_CreateDM(IReader*){NativeWorldUnavailable("legacy model_CreateDM");}
    virtual IRender_Visual* model_Create(LPCSTR name,IReader* data){auto* v=world->Level().Models().Create(name,data);world->PrepareVisual(*v);return v;}
    virtual IRender_Visual* model_CreateChild(LPCSTR name,IReader* data){auto* v=world->Level().Models().CreateChild(name,data);world->PrepareVisual(*v);return v;}
    virtual IRender_Visual* model_Duplicate(IRender_Visual* source){auto* v=world->Level().Models().Instance_Duplicate(source);world->PrepareVisual(*v);return v;}
    virtual void model_Delete(IRender_Visual*& v,BOOL discard){world->Level().Models().Delete(v,discard);}
    virtual void model_Delete(IRender_DetailModel*&){NativeWorldUnavailable("model_Delete(detail)");}
    virtual void model_Logging(BOOL b){world->Level().Models().Logging(b);}
    virtual void models_Prefetch()
    {
        NativeRenderResourcesDX11& resources = NativeResourcesDX11();
        resources.BeginTextureBatch();
        world->Level().Models().Prefetch([](IRender_Visual& visual, void* owner) {
            static_cast<NativeWorldScene*>(owner)->PrepareVisual(visual);
        }, world);
        resources.FinishTextureBatch();
    }
    virtual void models_Clear(BOOL complete){world->Level().Models().ClearPool(complete);}
    virtual BOOL occ_visible(vis_data& v){return world->Level().HOM().visible(v);}
    virtual BOOL occ_visible(Fbox& b){return world->Level().HOM().visible(b);}
    virtual BOOL occ_visible(sPoly& p){return world->Level().HOM().visible(p);}
    virtual void Calculate(){if(g_pGameLevel)world->Calculate();}
    virtual void Render()
    {
        // Sample the source menu query once. The frame scheduler preserves its
        // early branch before checking level/HUD or touching world resources.
        const bool menu=g_pGamePersistent&&g_pGamePersistent->OnRenderPPUI_query();
        world->Render(menu,g_pGameLevel&&g_pGameLevel->pHUD);
    }
    virtual void Screenshot(ScreenshotMode mode,LPCSTR name){NativeRenderScreenshot(u32(mode),name);}
    virtual void QueueGameSaveScreenshot(LPCSTR name) { NativeRenderScreenshot(SM_FOR_GAMESAVE, name); }
    virtual bool GameSaveScreenshotPending() const { return NativeGameSaveScreenshotPending(); }
    virtual void rmNear(){world->DepthRange(0,.02f);}
    virtual void rmFar(){world->DepthRange(.99999f,1);}
    virtual void rmNormal(){world->DepthRange(0,1);}
    virtual u32 memory_usage(){return NativeResourcesDX11().TextureMemoryBytes();}
};

NativeStartupRenderer* native_renderer=0;
}

NativeWorldScene& NativeGeometryScene()
{R_ASSERT(native_renderer);return native_renderer->WorldScene();}

void XR_R4_ENTRY(InitializeNativeRenderInterface)()
{
    VERIFY(!::Render||::Render==native_renderer);
    if(!native_renderer)native_renderer=xr_new<NativeStartupRenderer>();
    ::Render=native_renderer;
}
void XR_R4_ENTRY(DestroyNativeRenderInterface)()
{
    VERIFY(!native_renderer||::Render==native_renderer);
    if(::Render==native_renderer)::Render=0;
    xr_delete(native_renderer);
}
