#include "stdafx.h"
#include "IRenderDeviceBackend.h"
#include "RenderBackendSelection.h"
#include "NativeRenderStartup.h"
#include "RendererLaunchPlan.h"
#include <cctype>
#include <cstring>

IRenderDeviceBackend& GetLegacyRenderDeviceBackend();

int renderer_active_id = 0;

namespace
{
    int startupPreference = 0;
    string64 startupConfig = "user.ltx";
    bool nativeSelected = false;
    bool selectionFinal = false;
    bool backendBorrowed = false;
}

bool HasRenderLaunchSwitch(LPCSTR commandLine, LPCSTR option)
{
    return RendererLaunchPlan::HasSwitch(commandLine, option);
}

u32 GetActiveRendererId() { return static_cast<u32>(renderer_active_id); }
u32 GetStartupRendererPreference() { return static_cast<u32>(startupPreference); }
LPCSTR GetRendererConfigName() { return startupConfig; }

void SetActiveRendererFallbackToR1()
{
    R_ASSERT2(!nativeSelected, "Native R4 must not fall back to a legacy renderer.");
    renderer_active_id = 0;
}

bool ReadRendererProfile(LPCSTR configName, int& preference, int* sunQuality, int* textureLOD)
{
    string_path config;
    strcpy_s(config, configName);
    if (strext(config)) *strext(config) = 0;
    strcat(config, ".ltx");
    string_path fullName;
    FS.update_path(fullName, "$app_data_root$", config);
    if (!FS.exist(fullName)) strcpy_s(fullName, config);
    IReader* reader = FS.r_open(fullName);
    if (!reader) return false;
    preference = 0;
    if (sunQuality) *sunQuality = -1;
    if (textureLOD) *textureLOD = -1;
    string1024 line;
    while (!reader->eof())
    {
        reader->r_string(line, sizeof(line));
        RendererLaunchPlan::ProfileRenderer(line, preference);
        if (sunQuality) RendererLaunchPlan::ProfileInteger(line, "r2_sun_quality", *sunQuality);
        if (textureLOD) RendererLaunchPlan::ProfileInteger(line, "texture_lod", *textureLOD);
    }
    FS.r_close(reader);
    return true;
}

void SelectRenderDeviceBackend(LPCSTR commandLine)
{
    strcpy_s(startupConfig, "user.ltx");
    if (HasRenderLaunchSwitch(commandLine, "-ltx"))
        R_ASSERT2(RendererLaunchPlan::OptionValue(commandLine, "-ltx", startupConfig, sizeof(startupConfig)) && startupConfig[0],
                  "The -ltx option requires a profile filename of at most 63 bytes.");
#if defined(_WIN64) && !defined(DEDICATED_SERVER)
    startupPreference = 3;
#else
    startupPreference = 0;
    ReadRendererProfile(startupConfig, startupPreference);
#endif
    const bool forcedNative = HasRenderLaunchSwitch(commandLine, "-r4");
    R_ASSERT2(!forcedNative || (!HasRenderLaunchSwitch(commandLine, "-r1") &&
                               !HasRenderLaunchSwitch(commandLine, "-r2") &&
                               !HasRenderLaunchSwitch(commandLine, "-r2a")),
              "Choose one renderer launch switch: -r4 or the legacy R1/R2 switches.");
#ifdef DEDICATED_SERVER
    const int selected = 0;
#elif defined(_WIN64)
    const int selected = 3;
#else
    const int selected = RendererLaunchPlan::ActiveRenderer(commandLine, startupPreference);
#endif
    const bool requested = selected == 3;
    R_ASSERT2((!selectionFinal && !backendBorrowed) || requested == nativeSelected,
              "Renderer backend cannot change after its services are created.");
    renderer_active_id = selected;
    nativeSelected = requested;
    selectionFinal = true;
    if (nativeSelected) Msg("* Renderer backend: native Direct3D 11");
}

bool IsNativeDX11Backend() { return nativeSelected; }

IRenderDeviceBackend& GetRenderDeviceBackend()
{
    backendBorrowed = true;
    return nativeSelected ? GetNativeDX11Backend() : GetLegacyRenderDeviceBackend();
}
