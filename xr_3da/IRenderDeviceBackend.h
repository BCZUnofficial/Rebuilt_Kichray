#ifndef XR_RENDER_DEVICE_BACKEND_H
#define XR_RENDER_DEVICE_BACKEND_H
#pragma once

// Engine core types and ENGINE_API are supplied by the engine headers.
// This boundary exposes no graphics API objects or resource-manager types.
class CGammaControl;
struct RenderBackendStatistics;
class IFontRender;
class ILoadingRender;
class IUIRender;
class IEnvironmentRender;
class IEnvDescriptorRender;
class IEnvDescriptorMixerRender;
class IRainRender;
class ILensFlareRender;
class IThunderboltRender;
class IEffectShader;
class IWorldSpriteRender;
class EffectShaderRef;
class CKinematics;
namespace CDB { class TRI; }
class IThunderboltModel;
class IReader;

class IRenderDeviceBackend
{
public:
    enum State
    {
        Ready,
        Lost,
        NeedsReset
    };

    virtual ~IRenderDeviceBackend() {}

    virtual void Initialize(LPCSTR commandLine) = 0;
    virtual void CreateHardware(HWND window, u32& width, u32& height) = 0;
    virtual void ResetHardware(HWND window, u32& width, u32& height) = 0;
    virtual void DestroyHardware() = 0;
    virtual void Validate() = 0;
    virtual void LogDeviceRef(LPCSTR label) = 0;
    virtual State GetState() = 0;
    virtual BOOL IsReferenceDevice() = 0;
    virtual void SetupStates() = 0;

    // The legacy implementation maintains Device.Resources as its existing alias.
    virtual void CreateResources() = 0;
    virtual void DestroyResources() = 0;
    virtual void OnDeviceCreate(LPCSTR shaderLibrary) = 0;
    virtual void DestroyDeviceHelpers() = 0;
    virtual void OnDeviceDestroy(BOOL keepTextures) = 0;
    virtual void ResetBegin() = 0;
    virtual void ResetEnd() = 0;
    virtual void UpdateGamma() = 0;
    virtual void ApplyGamma(CGammaControl& gamma) = 0;

    // Callers own the returned service instances; creation does not touch the GPU.
    virtual IFontRender* CreateFontRender() = 0;
    virtual void DestroyFontRender(IFontRender*& instance) = 0;
    virtual ILoadingRender* CreateLoadingRender() = 0;
    virtual void DestroyLoadingRender(ILoadingRender*& instance) = 0;
    virtual void DrawConsoleBackground(u32 width, u32 height, BOOL halfScreen) = 0;
    virtual IUIRender& GetUIRender() = 0;
    virtual IEnvironmentRender* CreateEnvironmentRender() = 0;
    virtual void DestroyEnvironmentRender(IEnvironmentRender*& instance) = 0;
    virtual IEnvDescriptorRender* CreateEnvDescriptorRender() = 0;
    virtual void DestroyEnvDescriptorRender(IEnvDescriptorRender*& instance) = 0;
    virtual IEnvDescriptorMixerRender* CreateEnvDescriptorMixerRender() = 0;
    virtual void DestroyEnvDescriptorMixerRender(IEnvDescriptorMixerRender*& instance) = 0;

    // Effects own their implementations and release them through virtual Release.
    virtual IRainRender* CreateRainRender() = 0;
    virtual ILensFlareRender* CreateLensFlareRender() = 0;
    virtual IThunderboltRender* CreateThunderboltRender() = 0;
    virtual IEffectShader* CreateEffectShader(LPCSTR shader, LPCSTR texture) = 0;
    virtual IEffectShader* CreateWorldEffectShader(LPCSTR shader,LPCSTR texture) = 0;
    virtual IWorldSpriteRender* CreateWorldSpriteRender() = 0;
    virtual void PrepareWorldSpriteShader(const EffectShaderRef&) = 0;
    virtual void UploadDeferredTextures() = 0;
    virtual void FinishLevelTextureLoading() = 0;
    virtual void StoreNecessaryTextures() = 0;
    virtual IThunderboltModel* CreateThunderboltModel(IReader* reader) = 0;
    virtual void AddStaticWallmark(EffectShaderRef& shader, const Fvector& position,
        float size, CDB::TRI* triangle, Fvector* vertices) = 0;
    virtual void AddSkeletonWallmark(const Fmatrix* transform, CKinematics* object,
        EffectShaderRef& shader, const Fvector& start, const Fvector& direction, float size) = 0;
    virtual void DestroyNecessaryTextures() = 0;
    virtual void DumpMemoryUsage() = 0;
    virtual void DumpResources(bool brief) = 0;
    virtual void GetMemoryUsage(u32& baseBytes, u32& baseCount, u32& lightmapBytes, u32& lightmapCount) = 0;
    virtual const RenderBackendStatistics& GetStatistics() const = 0;
    virtual bool SupportsWorldRendering() const = 0;

    // A temporary output loss between GetState and BeginFrame skips this frame.
    virtual BOOL BeginFrame() = 0;
    // Overdraw runs before engine precache, while the scene is still open.
    virtual void PrepareFrameEnd() = 0;
    // The engine keeps Memory.dbg_check between these two operations.
    virtual void EndFrameCache() = 0;
    virtual void EndFrame() = 0;
    virtual void Clear() = 0;
    virtual void ClearTarget() = 0;
    virtual void OverdrawBegin() = 0;
    virtual void OverdrawEnd() = 0;
    virtual void SetMatrices(const Fmatrix& view, const Fmatrix& projection) = 0;
    virtual void SetProjection(const Fmatrix& projection) = 0;
};

// The selected backend outlives all of its resource owners.
// Selection is fixed before engine construction; callers borrow this reference.
ENGINE_API IRenderDeviceBackend& GetRenderDeviceBackend();

#endif
