#include "stdafx.h"
#include "NativeRenderModule.h"
#include "NativeRenderStartup.h"
#include "RenderBackendSelection.h"
#include <cstdlib>
#include <cstring>

namespace
{
#ifndef KR_STATIC_GAME
HMODULE module = 0;
#endif
NativeRenderModuleAPI api = {};

__declspec(noreturn) void ModuleFailure(LPCSTR operation, DWORD error)
{
    Msg("! R4 module: %s failed (Win32 error %lu)", operation, error);
    FATAL("Cannot load compatible xrRender_R4.dll; use the complete matching engine build.");
    std::abort();
}

const NativeRenderModuleAPI& LoadModule()
{
    if (api.GetBackend) return api;
    R_ASSERT2(IsNativeDX11Backend(), "R4 module requested by a legacy renderer");
#ifdef KR_STATIC_GAME
    NativeRenderQueryInterface query = xrRender_QueryInterface;
#else
    string_path path;
    const DWORD length = GetModuleFileNameA(0, path, sizeof(path));
    if (!length || length >= sizeof(path)) ModuleFailure("resolve executable path", GetLastError());
    char* name = std::strrchr(path, '\\');
    if (!name) ModuleFailure("resolve renderer directory", ERROR_BAD_PATHNAME);
    ++name;
    if (strcpy_s(name, sizeof(path) - (name - path), "xrRender_R4.dll"))
        ModuleFailure("resolve renderer filename", ERROR_INSUFFICIENT_BUFFER);
    Log("Loading DLL:", path);
    HMODULE loaded = LoadLibraryExA(path, 0, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!loaded) ModuleFailure("LoadLibraryEx", GetLastError());
    NativeRenderQueryInterface query = reinterpret_cast<NativeRenderQueryInterface>(
        GetProcAddress(loaded, "xrRender_QueryInterface"));
    if (!query)
    {
        const DWORD error = GetLastError();
        FreeLibrary(loaded);
        ModuleFailure("xrRender_QueryInterface", error);
    }
#endif
    const NativeRenderModuleAPI* result = query(NativeRenderModuleVersion, sizeof(NativeRenderModuleAPI));
    if (!result || result->size != sizeof(NativeRenderModuleAPI) ||
        result->version != NativeRenderModuleVersion || !result->GetBackend ||
        !result->InitializeInterface || !result->DestroyInterface || !result->InitializeConsole)
    {
#ifndef KR_STATIC_GAME
        FreeLibrary(loaded);
#endif
        ModuleFailure("module ABI check", ERROR_REVISION_MISMATCH);
    }
    api = *result;
#ifdef KR_STATIC_GAME
    Msg("* R4 linked: ABI %u", api.version);
#else
    module = loaded;
    Msg("* R4 module loaded: xrRender_R4.dll, ABI %u", api.version);
#endif
    return api;
}
}

IRenderDeviceBackend& GetNativeDX11Backend()
{
    IRenderDeviceBackend* backend = LoadModule().GetBackend();
    R_ASSERT2(backend, "R4 module returned no device backend");
    return *backend;
}
void InitializeNativeRenderInterface() { LoadModule().InitializeInterface(); }
void NativeRenderInitializeConsole() { LoadModule().InitializeConsole(); }
void DestroyNativeRenderInterface()
{
    if (api.DestroyInterface) api.DestroyInterface();
}
void UnloadNativeRenderModule()
{
    if (!api.GetBackend) return;
#ifdef KR_STATIC_GAME
    api = NativeRenderModuleAPI();
    Msg("* R4 linked interface released");
#else
    HMODULE loaded = module;
    module = 0;
    api = NativeRenderModuleAPI();
    if (!FreeLibrary(loaded)) ModuleFailure("FreeLibrary", GetLastError());
    Msg("* R4 module unloaded: xrRender_R4.dll");
#endif
}
