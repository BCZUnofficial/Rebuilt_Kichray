#pragma once
#include <cstdint>

class IRenderDeviceBackend;

// Renderer modules use the same engine headers, compiler and runtime. Bump the
// version when this table or the shared C++ renderer interfaces change ABI.
enum { NativeRenderModuleVersion = 1 };
struct NativeRenderModuleAPI
{
    std::uint32_t size;
    std::uint32_t version;
    IRenderDeviceBackend* (__cdecl *GetBackend)();
    void (__cdecl *InitializeInterface)();
    void (__cdecl *DestroyInterface)();
    void (__cdecl *InitializeConsole)();
};
typedef const NativeRenderModuleAPI* (__cdecl *NativeRenderQueryInterface)(
    std::uint32_t version, std::uint32_t size);

#ifdef KR_STATIC_GAME
extern "C" const NativeRenderModuleAPI* __cdecl xrRender_QueryInterface(std::uint32_t version, std::uint32_t size);
#endif

// Engine-owned loader. Only call after every renderer service owner is gone.
void UnloadNativeRenderModule();
