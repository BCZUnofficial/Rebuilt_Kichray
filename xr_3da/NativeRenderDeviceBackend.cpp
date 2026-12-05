#include "stdafx.h"
#include "NativeWorldScene.h"
#include "NativeWorldEffectMaterials.h"
#include "NativeWorldWallmarksPass.h"
#include "NativeWallmarks.h"
#include "IRenderDeviceBackend.h"
#include "RenderBackendSelection.h"
#include "RenderBackendStatistics.h"
#include "NativeRenderStartup.h"
#include "NativeDeviceDX11.h"
#include "NativeRenderResourcesDX11.h"
#include "NativeMenuRenderDX11.h"
#include "NativeScreenshotDX11.h"
#include "FontRenderNative.h"
#include "LoadingRenderNative.h"
#include "UIRenderNative.h"
#include "EnvironmentRenderNative.h"
#include "EnvironmentEffectsRenderNative.h"
#include "render.h"
#include "xr_IOconsole.h"
#include <cstdlib>

extern ENGINE_API xr_token* vid_mode_token;
HRESULT NativeApplyOutputGammaDX11(NativeDeviceDX11&, const GammaRamp&);

namespace
{
NativeDeviceDX11 device;
NativeRenderResourcesDX11* resources = 0;
RenderBackendStatistics statistics = {};
NativeMenuRenderDX11 menu;
NativeScreenshotDX11 screenshots;
NativeDeviceDX11::Driver selectedDriver = NativeDeviceDX11::Driver::Hardware;
bool debugDevice = false;
bool ownsVideoModes = false;
u64 attemptedGammaGeneration = 0;
Fmatrix currentView;
Fmatrix currentProjection;

void CheckResult(const NativeDeviceDX11::Result& result, LPCSTR operation)
{
    if (result.status != NativeDeviceDX11::Status::Fatal) return;
    Msg("! R4 %s failed: HRESULT=0x%08x, removed=0x%08x", operation,
        u32(result.hr), u32(result.removed_reason));
    FATAL("Native DX11 device operation failed; see HRESULT in log");
    std::abort();
}

void CheckHR(HRESULT result, LPCSTR operation)
{
    if (SUCCEEDED(result)) return;
    Msg("! R4 %s failed: HRESULT=0x%08x", operation, u32(result));
    FATAL("Native DX11 startup service failed; see HRESULT in log");
    std::abort();
}

void FillVideoModes()
{
    if (vid_mode_token) return;
    xr_vector<LPCSTR> names;
    DEVMODEA mode = {};
    mode.dmSize = sizeof(mode);
    for (DWORD index = 0; EnumDisplaySettingsA(0, index, &mode); ++index)
    {
        if (mode.dmBitsPerPel != 32 || mode.dmPelsWidth < 800) continue;
        string64 name;
        sprintf_s(name, "%ux%u", mode.dmPelsWidth, mode.dmPelsHeight);
        bool duplicate = false;
        for (u32 i = 0; i < names.size(); ++i)
            if (!stricmp(name, names[i])) { duplicate = true; break; }
        if (!duplicate) names.push_back(xr_strdup(name));
    }
    R_ASSERT2(!names.empty(), "R4: no 32-bit display modes available");
    vid_mode_token = xr_alloc<xr_token>(names.size() + 1);
    for (u32 i = 0; i < names.size(); ++i)
    {
        vid_mode_token[i].id = i;
        vid_mode_token[i].name = names[i];
    }
    vid_mode_token[names.size()].id = -1;
    vid_mode_token[names.size()].name = 0;
    ownsVideoModes = true;
}

NativeDeviceDX11::Config MakeConfig(HWND window)
{
    FillVideoModes();
    NativeDeviceDX11::Config config;
    config.window = window;
    config.windowed = !psDeviceFlags.test(rsFullscreen);
    config.vsync = psDeviceFlags.test(rsVSync) != FALSE;
    config.driver = selectedDriver;
    config.debug_layer = debugDevice;
    if (!config.windowed)
    {
        string64 name;
        sprintf_s(name, "%dx%d", psCurrentVidMode[0], psCurrentVidMode[1]);
        bool found = false;
        for (u32 i = 0; vid_mode_token[i].name; ++i)
            if (!stricmp(name, vid_mode_token[i].name)) { found = true; break; }
        if (!found)
        {
            string64 command;
            sprintf_s(command, "vid_mode %s", vid_mode_token[0].name);
            Console->Execute(command);
        }
    }
    config.width = psCurrentVidMode[0];
    config.height = psCurrentVidMode[1];
    // SoC's refresh60 flag means the default refresh, not a forced 60 Hz.
    if (!config.windowed && !psDeviceFlags.test(rsRefresh60hz))
    {
        DEVMODEA mode = {};
        mode.dmSize = sizeof(mode);
        for (DWORD index = 0; EnumDisplaySettingsA(0, index, &mode); ++index)
            if (mode.dmBitsPerPel == 32 && mode.dmPelsWidth == config.width &&
                mode.dmPelsHeight == config.height &&
                mode.dmDisplayFrequency > config.refresh_numerator)
                config.refresh_numerator = mode.dmDisplayFrequency;
    }
    return config;
}

void PrepareExclusiveWindow(HWND window, const NativeDeviceDX11::Config& config)
{
    if (config.windowed) return;
    // DXGI may accept fullscreen creation on a hidden window as a windowed
    // swapchain. Make the engine-owned window visible before acquiring output.
    SetWindowLong(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    ShowWindow(window, SW_SHOW);
    SetForegroundWindow(window);
}

void UpdateWindow(HWND window, const NativeDeviceDX11::Config& config)
{
    if (config.windowed)
    {
        DWORD style = WS_BORDER | WS_DLGFRAME | WS_VISIBLE | WS_SYSMENU | WS_MINIMIZEBOX;
        SetWindowLong(window, GWL_STYLE, style);
        RECT bounds;
        if (HasRenderLaunchSwitch(Core.Params, "-center_screen"))
        {
            RECT desktop;
            GetClientRect(GetDesktopWindow(), &desktop);
            SetRect(&bounds, (desktop.right - config.width) / 2,
                (desktop.bottom - config.height) / 2,
                (desktop.right + config.width) / 2, (desktop.bottom + config.height) / 2);
        }
        else SetRect(&bounds, 0, 0, config.width, config.height);
        AdjustWindowRect(&bounds, style, FALSE);
        SetWindowPos(window, HWND_TOP, bounds.left, bounds.top,
            bounds.right - bounds.left, bounds.bottom - bounds.top,
            SWP_SHOWWINDOW | SWP_NOCOPYBITS | SWP_DRAWFRAME);
    }
    else SetWindowLong(window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
    ShowCursor(FALSE);
    SetForegroundWindow(window);
}

class NativeRenderDeviceBackend : public IRenderDeviceBackend
{
public:
    virtual void Initialize(LPCSTR commandLine)
    {
        R_ASSERT2(!HW.pDevice && !HW.pD3D, "R4 must start without a legacy device");
        selectedDriver = HasRenderLaunchSwitch(commandLine, "-r4_warp") ?
            NativeDeviceDX11::Driver::Warp : HasRenderLaunchSwitch(commandLine, "-gpu_ref") ?
            NativeDeviceDX11::Driver::Reference : NativeDeviceDX11::Driver::Hardware;
        debugDevice = HasRenderLaunchSwitch(commandLine, "-r4_debug");
        R_ASSERT2(!HasRenderLaunchSwitch(commandLine, "-gpu_sw"),
            "R4 has no software vertex mode; use explicit -r4_warp for a software-device test");
        R_ASSERT2(!HasRenderLaunchSwitch(commandLine, "-demomode"),
            "R4 startup stage cannot play world demos; use R2 for demo playback");
    }
    virtual void CreateHardware(HWND window, u32& width, u32& height)
    {
        NativeDeviceDX11::Config config = MakeConfig(window);
        PrepareExclusiveWindow(window, config);
        CheckResult(device.Create(config), "Create");
        width = device.BorrowedView().width;
        height = device.BorrowedView().height;
        UpdateWindow(window, config);
        Msg("* R4: standalone DX11 feature level 11.0, %ux%u, %s", width, height,
            selectedDriver == NativeDeviceDX11::Driver::Hardware ? "hardware" : "explicit software test");
    }
    virtual void ResetHardware(HWND window, u32& width, u32& height)
    {
        NativeDeviceDX11::Config config = MakeConfig(window);
        PrepareExclusiveWindow(window, config);
        CheckResult(device.Reset(config), "Reset");
        width = device.BorrowedView().width;
        height = device.BorrowedView().height;
        UpdateWindow(window, config);
    }
    virtual void DestroyHardware()
    {
        device.Destroy();
        if (ownsVideoModes)
        {
            for (u32 i = 0; vid_mode_token[i].name; ++i) xr_free(vid_mode_token[i].name);
            xr_free(vid_mode_token);
            ownsVideoModes = false;
        }
        R_ASSERT2(!HW.pDevice && !HW.pD3D, "R4 created a legacy device unexpectedly");
    }
    virtual void Validate() { R_ASSERT(device.BorrowedView().device); }
    virtual void LogDeviceRef(LPCSTR label)
    {
        Msg("* R4 %s: device generation %I64u, target generation %I64u", label,
            device.BorrowedView().device_generation, device.BorrowedView().target_generation);
    }
    virtual State GetState()
    {
        NativeDeviceDX11::Result result = device.Poll();
        CheckResult(result, "Poll");
        const NativeDeviceDX11::View view = device.BorrowedView();
        if (result.status == NativeDeviceDX11::Status::Ready && view.fullscreen &&
            view.fullscreen_generation != attemptedGammaGeneration)
            Device.Gamma.Update();
        return result.status == NativeDeviceDX11::Status::Ready ? Ready : Lost;
    }
    virtual BOOL IsReferenceDevice() { return selectedDriver == NativeDeviceDX11::Driver::Reference; }
    virtual void SetupStates()
    {
        currentView.identity();
        currentProjection.identity();
        NativeRenderSetupSamplerDefaults();
    }
    virtual void CreateResources()
    {
        R_ASSERT(!Device.Resources);
        // Early CPU service owners borrow this cache; no legacy manager is created.
        NativeResourcesDX11();
    }
    virtual void DestroyResources() { xr_delete(resources); }
    virtual void OnDeviceCreate(LPCSTR shaderLibrary)
    {
        R_ASSERT(shaderLibrary && shaderLibrary[0]);
        Device.Gamma.Update();
        ::Render->create();
        Device.Statistic->OnDeviceCreate();
    }
    virtual void DestroyDeviceHelpers() {}
    virtual void OnDeviceDestroy(BOOL keepTextures)
    {
        R_ASSERT2(!keepTextures, "Native startup shutdown cannot retain GPU resources");
        Device.Statistic->OnDeviceDestroy();
        ::Render->destroy();
        NativeResourcesDX11().ResetDeviceResources();
    }
    virtual void ResetBegin()
    {
        ::Render->reset_begin();
        NativeResourcesDX11().InvalidateBindings();
    }
    virtual void ResetEnd()
    {
        ::Render->reset_end();
        Device.Gamma.Update();
    }
    virtual void UpdateGamma() { Device.Gamma.Update(); }
    virtual void ApplyGamma(CGammaControl& gamma)
    {
        const NativeDeviceDX11::View view = device.BorrowedView();
        if (!view.device || !view.fullscreen) return;
        GammaRamp ramp;
        gamma.GenLUT(ramp);
        HRESULT result = NativeApplyOutputGammaDX11(device, ramp);
        attemptedGammaGeneration = view.fullscreen_generation;
        if (FAILED(result)) Msg("! R4 output gamma unavailable: HRESULT=0x%08x", u32(result));
        else Msg("* R4 output gamma applied: fullscreen generation %I64u", view.fullscreen_generation);
    }
    virtual IFontRender* CreateFontRender() { return xr_new<FontRenderNative>(); }
    virtual void DestroyFontRender(IFontRender*& instance) { xr_delete(instance); }
    virtual ILoadingRender* CreateLoadingRender() { return xr_new<LoadingRenderNative>(); }
    virtual void DestroyLoadingRender(ILoadingRender*& instance) { xr_delete(instance); }
    virtual void DrawConsoleBackground(u32 width, u32 height, BOOL halfScreen)
    {
        Irect rect; rect.set(0, 0, width, halfScreen ? height / 2 : height);
        NativeResourcesDX11().ClearRectangle(rect, color_rgba(32,32,32,255));
    }
    virtual IUIRender& GetUIRender() { static UIRenderNative ui; return ui; }
    virtual IEnvironmentRender* CreateEnvironmentRender() { return xr_new<EnvironmentRenderNative>(); }
    virtual void DestroyEnvironmentRender(IEnvironmentRender*& instance) { xr_delete(instance); }
    virtual IEnvDescriptorRender* CreateEnvDescriptorRender() { return xr_new<EnvDescriptorRenderNative>(); }
    virtual void DestroyEnvDescriptorRender(IEnvDescriptorRender*& instance) { xr_delete(instance); }
    virtual IEnvDescriptorMixerRender* CreateEnvDescriptorMixerRender() { return xr_new<EnvDescriptorMixerRenderNative>(); }
    virtual void DestroyEnvDescriptorMixerRender(IEnvDescriptorMixerRender*& instance) { xr_delete(instance); }
    virtual IRainRender* CreateRainRender() { return xr_new<RainRenderNative>(); }
    virtual ILensFlareRender* CreateLensFlareRender() { return xr_new<LensFlareRenderNative>(); }
    virtual IThunderboltRender* CreateThunderboltRender() { return xr_new<ThunderboltRenderNative>(); }
    virtual IEffectShader* CreateEffectShader(LPCSTR shader, LPCSTR texture) { return xr_new<EffectShaderNative>(shader, texture); }
    virtual IEffectShader* CreateWorldEffectShader(LPCSTR shader,LPCSTR texture) {return NativeGeometryScene().Effects().Create(shader,texture);}
    virtual IWorldSpriteRender* CreateWorldSpriteRender() {return NativeGeometryScene().Sprites().CreateGeometry();}
    virtual void PrepareWorldSpriteShader(const EffectShaderRef& shader) {NativeGeometryScene().Sprites().Prepare(shader);}
    virtual void UploadDeferredTextures() {NativeResourcesDX11().UploadDeferredTextures();}
    virtual void FinishLevelTextureLoading() {NativeGeometryScene().FinishTextureLoad();}
    virtual void StoreNecessaryTextures() {FATAL("R4: -nes_texture_storing requires the source necessary-texture cache owner");}
    virtual IThunderboltModel* CreateThunderboltModel(IReader* reader) { return xr_new<ThunderboltModelNative>(reader); }
    virtual void AddStaticWallmark(EffectShaderRef& shader,const Fvector& position,float size,CDB::TRI* triangle,Fvector* vertices)
    {
        if (triangle->suppress_wm) return;
        auto* marks=NativeGeometryScene().Wallmarks();R_ASSERT(marks);
        marks->Manager().AddStaticWallmark(triangle,vertices,position,NativeWorldWallmarkMaterial(shader),size);
    }
    virtual void AddSkeletonWallmark(const Fmatrix* transform,CKinematics* object,EffectShaderRef& shader,const Fvector& start,const Fvector& direction,float size)
    {
        auto* marks=NativeGeometryScene().Wallmarks();R_ASSERT(marks);auto material=NativeWorldWallmarkMaterial(shader);
        marks->Manager().AddSkeletonWallmark(transform,object,material,start,direction,size);
    }
    // Native resources have explicit owners, and no legacy necessary-texture cache.
    virtual void DestroyNecessaryTextures() {}
    virtual void DumpMemoryUsage() { NativeRenderDumpMemory(); }
    virtual void DumpResources(bool brief) { NativeRenderDumpResources(brief); }
    virtual void GetMemoryUsage(u32& baseBytes, u32& baseCount, u32& lightmapBytes, u32& lightmapCount)
    {
        if(resources)resources->GetSourceMemoryUsage(baseBytes,baseCount,lightmapBytes,lightmapCount);
        else baseBytes=baseCount=lightmapBytes=lightmapCount=0;
    }
    virtual const RenderBackendStatistics& GetStatistics() const { return statistics; }
    virtual bool SupportsWorldRendering() const { return true; }
    virtual BOOL BeginFrame()
    {
        const NativeDeviceDX11::Result result = device.BeginFrame();
        CheckResult(result, "BeginFrame");
        if (result.status != NativeDeviceDX11::Status::Ready) return FALSE;
        ZeroMemory(&statistics, sizeof(statistics));
        NativeResourcesDX11().BeginFrame(Device.dwWidth, Device.dwHeight);
        NativeGeometryScene().BeginGeometryFrame();
        NativeResourcesDX11().SetCullMode(NativeCullCounterClockwise);
        return TRUE;
    }
    virtual void PrepareFrameEnd() { Validate(); }
    virtual void EndFrameCache() { NativeResourcesDX11().InvalidateBindings(); }
    virtual void EndFrame()
    {
        const HRESULT capture = screenshots.CapturePresentedFrame();
        if (FAILED(capture))
            screenshots.ReportCaptureFailure(capture);
        NativeDeviceDX11::Result result = device.Present();
        CheckResult(result, "Present");
        if (result.status == NativeDeviceDX11::Status::Ready && result.hr == S_OK)
            screenshots.CommitPresentedFrame();
    }
    virtual void Clear()
    {
        const float black[4] = {0,0,0,1};
        u32 flags = NativeDeviceDX11::ClearDepth | NativeDeviceDX11::ClearStencil;
        if (psDeviceFlags.test(rsClearBB)) flags |= NativeDeviceDX11::ClearColor;
        CheckResult(device.Clear(flags, black, 1.f, 0), "Clear");
    }
    virtual void ClearTarget()
    {
        const float black[4] = {0,0,0,1};
        CheckResult(device.Clear(NativeDeviceDX11::ClearColor, black, 1.f, 0), "ClearTarget");
    }
    virtual void OverdrawBegin() { FATAL("R4 world overdraw view is not available in the startup stage"); }
    virtual void OverdrawEnd() { FATAL("R4 world overdraw view is not available in the startup stage"); }
    virtual void SetMatrices(const Fmatrix& view, const Fmatrix& projection)
    {
        currentView.set(view);
        currentProjection.set(projection);
    }
    virtual void SetProjection(const Fmatrix& projection) { currentProjection.set(projection); }
};
}

IRenderDeviceBackend& XR_R4_ENTRY(GetNativeDX11Backend)() { static NativeRenderDeviceBackend backend; return backend; }
NativeDeviceDX11& NativeDevice() { return device; }
RenderBackendStatistics& NativeStatisticsDX11() { return statistics; }
const Fmatrix& NativeViewMatrixDX11() { return currentView; }
const Fmatrix& NativeProjectionMatrixDX11() { return currentProjection; }
NativeRenderResourcesDX11& NativeResourcesDX11()
{
    if (!resources)
    {
        // xr_new forwards constructor arguments as const references; this owner
        // intentionally borrows the mutable device. Use the same engine allocator.
        void* storage = Memory.mem_alloc(sizeof(NativeRenderResourcesDX11));
        resources = new (storage) NativeRenderResourcesDX11(device);
    }
    return *resources;
}
void NativeRenderApplyAnisotropy(u32 value) { NativeResourcesDX11().ApplyAnisotropy(value); }
void NativeRenderApplyMipBias(float value) { NativeResourcesDX11().ApplyMipBias(value); }
void NativeRenderSetupSamplerDefaults() { NativeResourcesDX11().SetSamplerGlobals(4, -.5f); }
void NativeRenderDumpMemory()
{
    Msg("* R4 texture storage: %u bytes, %u objects", resources ? resources->TextureMemoryBytes() : 0,
        resources ? resources->TextureCount() : 0);
}
void NativeRenderDumpResources(bool brief) { if (resources) resources->DumpResources(brief); }
void NativeStartupCreate()
{
    CheckHR(menu.Initialize(device), "menu initialize");
    CheckHR(screenshots.Initialize(device), "screenshot initialize");
}
void NativeStartupDestroy() { screenshots.Destroy(); menu.Destroy(); }
void NativeStartupResetBegin() { screenshots.ResetBegin(); menu.ResetBegin(); }
void NativeStartupResetEnd()
{
    CheckHR(menu.ResetEnd(), "menu reset");
    CheckHR(screenshots.ResetEnd(), "screenshot reset");
}
void NativeRenderMenu() { CheckHR(menu.MenuRender(), "menu draw"); }
bool NativeGameSaveScreenshotPending() { return screenshots.GameSavePending(); }
void NativeCancelScreenshots() { screenshots.CancelRequests(); }
void NativeRenderScreenshot(u32 mode, LPCSTR name)
{
    HRESULT result = screenshots.Screenshot(mode, name);
    if (FAILED(result)) Msg("! R4 screenshot was not saved: mode=%u, HRESULT=0x%08x", mode, u32(result));
}
