#pragma once

// Selection happens before engine/console construction, and is immutable while
// renderer services exist. Graphics settings do not change this process choice.
void SelectRenderDeviceBackend(LPCSTR commandLine);
ENGINE_API bool IsNativeDX11Backend();
ENGINE_API bool HasRenderLaunchSwitch(LPCSTR commandLine, LPCSTR option);

ENGINE_API u32 GetActiveRendererId();
u32 GetStartupRendererPreference();
LPCSTR GetRendererConfigName();
bool ReadRendererProfile(LPCSTR configName, int& preference, int* sunQuality = 0, int* textureLOD = 0);
void SetActiveRendererFallbackToR1();
