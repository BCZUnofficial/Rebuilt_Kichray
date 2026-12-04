#pragma once

class IRenderDeviceBackend;
class NativeDeviceDX11;

IRenderDeviceBackend& GetNativeDX11Backend();
NativeDeviceDX11& NativeDevice();
void InitializeNativeRenderInterface();
void DestroyNativeRenderInterface();
void NativeRenderInitializeConsole();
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
