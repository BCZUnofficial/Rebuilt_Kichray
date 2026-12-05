#pragma once

class IRenderDeviceBackend;
class NativeDeviceDX11;

IRenderDeviceBackend& GetNativeDX11Backend();
NativeDeviceDX11& NativeDevice();
void InitializeNativeRenderInterface();
void DestroyNativeRenderInterface();
void NativeRenderInitializeConsole();

#ifdef KR_STATIC_GAME
// The EXE owns the dispatch wrappers. The linked renderer owns their targets.
namespace native_r4 {
    IRenderDeviceBackend& GetNativeDX11Backend();
    void InitializeNativeRenderInterface();
    void DestroyNativeRenderInterface();
    void NativeRenderInitializeConsole();
}
#define XR_R4_ENTRY(function) native_r4::function
#else
#define XR_R4_ENTRY(function) function
#endif
void NativeRenderApplyTextureFiltering();
void NativeRenderApplyAnisotropy(u32 value);
void NativeRenderApplyMipBias(float value);
void NativeRenderSetupSamplerDefaults();
void NativeRenderDumpMemory();
void NativeRenderDumpResources(bool brief);

struct RenderBackendStatistics;
RenderBackendStatistics& NativeStatisticsDX11();
void NativeStartupCreate();
void NativeStartupDestroy();
void NativeStartupResetBegin();
void NativeStartupResetEnd();
void NativeRenderMenu();
void NativeRenderScreenshot(u32 mode, LPCSTR name);
bool NativeGameSaveScreenshotPending();
void NativeCancelScreenshots();
void NativeRestoreMenuAfterWorldRequest();
void NativeProcessStartupCommands();
const Fmatrix& NativeViewMatrixDX11();
const Fmatrix& NativeProjectionMatrixDX11();
