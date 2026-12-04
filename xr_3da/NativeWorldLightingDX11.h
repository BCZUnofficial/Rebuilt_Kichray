#pragma once
#include "NativeWorldGeometryDX11.h"
#include "NativeLevelWaterViewDX11.h"
#include "NativeWaterDirectViewDX11.h"

class NativeWorldVertexStreamDX11;
struct ID3D11SamplerState;

// Explicit selected SoC source profile. Never inferred from D3D11 quality caps.
struct NativeWorldLightingProfileDX11
{
    std::uint32_t shadow_size=2048;
    std::uint32_t sun_shadow_size=2048;
    bool hardware_shadow=true,hardware_pcf=true,fp16_blend=true;
    bool static_sun=false,shadow_jitter=false,sun_filter=false;
    bool null_shadow_color=true,translucent_shadows=false;
    bool nv_stencil=true;
    bool near_sun_pcss=false, sun_temporal=false;
    enum class SunFarFilter : std::uint8_t { Single, Wide, Contact };
    SunFarFilter sun_far_filter = SunFarFilter::Contact;
};
struct NativeWorldLightingConstantsDX11
{
    // Shader rows, identical matrix convention to NativeWorldConstantsDX11.
    float world_view_projection[16],texgen[16],texgen_jitter[16];
    float shadow[16],sunmask[12],lightmap[8];
    float light_position[4],light_direction[4],light_color[4],material[4];
};
struct NativeWorldDepthBoundsDX11
{
    bool enabled=false;float minimum=0,maximum=1;
};
struct NativeWorldSunDrawDX11
{
    struct Water
    {
        NativeLevelWaterViewDX11 grid;
        NativeWaterDirectViewDX11 direct;
        ID3D11ShaderResourceView* vertical=nullptr;
        ID3D11ShaderResourceView* horizontal=nullptr;
        ID3D11ShaderResourceView* ripple_normal=nullptr;
        struct Constants
        {
            float eye_to_world[12]{}, grid[4]{}, limits[4]{}, sun_direction[4]{}, projection[4]{}, irradiance[4]{};
            float weather[4]{}, ripple_animation[4]{}; // Vertical/horizontal tile travel, reserved, seconds since rain.
        } constants;
        static constexpr float MaxDepth=4.5f;
    } water;
    struct History {
        float previous_clip_from_eye[16]{}, params[4]{};
    } history;
    enum Phase { Near,Far,Luminance } phase=Near;
    NativeWorldLightingConstantsDX11 constants{};
    float mask_direction[4]{}; // Source -normalize(L_dir)*sqrt(intensity+EPS).
    float clip_depth=0;        // Projected source sun-near boundary.
    std::uint32_t marker=5;
    NativeWorldDepthBoundsDX11 depth_bounds;
    NativeTextureDX11* cloud_mask=nullptr;
    std::uint32_t continual_time=0;
};
struct NativeWorldLocalDrawDX11
{
    enum Volume { Point,Spot,OmniPart } volume=Point;
    enum Element { Unshadowed,Normal,FullSize,Translucent } element=Unshadowed;
    NativeWorldLightingConstantsDX11 constants{};
    std::uint32_t marker=5;
    NativeWorldDepthBoundsDX11 depth_bounds;
    NativeTextureDX11* projector=nullptr;
    std::uint32_t continual_time=0;
    bool near_intersect=false; // Reflected source front/back volume selection.
};

class NativeWorldLightingDX11
{
public:
    struct Targets
    {
        // Borrowed native views, valid until Resize/ReleaseTargets/destruction.
        ID3D11ShaderResourceView* accumulator=nullptr;
        ID3D11RenderTargetView* accumulator_target=nullptr;
        ID3D11ShaderResourceView* material_lut=nullptr; // 128x256x4, source A8L8 mapping.
        std::uint32_t width=0,height=0;
    };
    struct ShadowTargets
    {
        ID3D11ShaderResourceView* depth=nullptr;
        ID3D11DepthStencilView* depth_target=nullptr;
        ID3D11ShaderResourceView* color=nullptr;
        ID3D11RenderTargetView* color_target=nullptr;
        std::uint32_t size=0;
    };
    struct JitterInput
    {
        ID3D11ShaderResourceView* texture;
        ID3D11SamplerState* sampler;
    };
    using RandomInt=int(*)(void* owner,int minimum,int maximum); // Source randI, upper exclusive.
    NativeWorldLightingDX11(NativeDeviceDX11&,NativeRenderResourcesDX11&,
                            NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldLightingDX11();
    NativeWorldLightingDX11(const NativeWorldLightingDX11&)=delete;
    NativeWorldLightingDX11& operator=(const NativeWorldLightingDX11&)=delete;
    HRESULT Create(const NativeWorldLightingProfileDX11&,RandomInt,void* random_owner);
    // Source reset deletes/recreates CRenderTarget, including random jitter.
    // Shader programs/immutable meshes may remain cached. Call Resize next.
    HRESULT ResetSourceTargets(RandomInt,void* random_owner);
    HRESULT SetMipBias(float source_bias);
    HRESULT Resize(std::uint32_t width,std::uint32_t height);
    void ReleaseTargets();
    // Retains one current-frame rain mask; null disables the coat immediately.
    // The rain owner validates dimensions/device before publishing this view.
    void SetSurfaceWetness(ID3D11ShaderResourceView*,std::uint32_t source_frame);
    Targets BorrowedTargets() const;
    ShadowTargets BorrowedShadowTargets(bool sun=false) const;
    ID3D11RenderTargetView* SunContactEdges() const;
    ID3D11DepthStencilView* BeginSunContact();
    JitterInput BorrowedJitter0() const;
    ID3D11ShaderResourceView* BorrowedMaterialLUT() const;
    // Clears once for the supplied source frame ID. Caller renders source
    // emissive geometry immediately after the first call, before light draws.
    HRESULT BeginAccumulator(std::uint32_t source_frame);
    HRESULT SunMask(const NativeWorldSunDrawDX11&);
    HRESULT Sun(const NativeWorldSunDrawDX11&);
    bool UsesWaterCaustics() const;
    HRESULT SunBlend(std::uint32_t marker); // Source non-FP16 copy only.
    HRESULT Local(const NativeWorldLocalDrawDX11&);
    HRESULT Reflected(const NativeWorldLocalDrawDX11&);
    // Caller first enables geometry Shadow color writes. These initialize the
    // existing source color target, retaining the active caster phase/cull.
    HRESULT BeginTranslucentSun();
    HRESULT BeginTranslucentSpot(std::uint32_t x,std::uint32_t y,
        std::uint32_t size,bool omni,NativeTextureDX11* projector,
        std::uint32_t continual_time);
    // Source phase_occq, exact volume and state. Query lifetime is caller-owned.
    HRESULT BeginOcclusionPhase();
    HRESULT DrawOcclusionVolume(const NativeWorldLocalDrawDX11&);
    // Source no-color stencil optimization; preserves current OM targets.
    // Combine/scene transfer pass explicit ref1/readFF. Internal sun/local use
    // their raw marker and FF. The source TL allocation still advances the ring.
    HRESULT OptimizeStencil(std::uint32_t reference,std::uint32_t read_mask,
                            const NativeWorldDepthBoundsDX11& bounds=NativeWorldDepthBoundsDX11());
    // Explicit atlas depth clear. Rect uses source exclusive pixel endpoints;
    // it affects clear coverage only, never caster rasterization/scissor.
    HRESULT ClearShadowDepth(const std::int32_t* rectangle=nullptr,bool sun=false);
    const char* LastDiagnostic() const;
private:
    struct Impl;Impl* impl_;
};
