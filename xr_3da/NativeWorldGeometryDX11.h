#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include "NativeHudRainHistory.h"
#include "NativeWaterMaterial.h"
#include "NativeWaterStepRipples.h"

struct NativeWaterDirectViewDX11;
class NativeDeviceDX11;
class NativeRenderResourcesDX11;
struct NativeTextureDX11;
struct ID3D11ShaderResourceView;
struct ID3D11SamplerState;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;
struct ID3D11Buffer;
struct NativeWorldVertexBufferDX11;
struct NativeWorldIndexBufferDX11;
struct NativeWorldProgramDX11;

// Source data descriptions, not legacy graphics objects or intercepted calls.
enum class NativeWorldVertexTypeDX11 : std::uint8_t
{
    Float1, Float2, Float3, Float4, ColorBGRA8, UByte4, Short2, Short4,
    UByte4N, Short2N, Short4N, UShort2N, UShort4N, UDec3, Dec3N, Half2, Half4
};
enum class NativeWorldSemanticDX11 : std::uint8_t
{
    Position, BlendWeight, BlendIndices, Normal, PointSize, Texcoord,
    Tangent, Binormal, TessFactor, PositionT, Color, Fog, Depth, Sample
};
struct NativeWorldVertexElementDX11
{
    std::uint16_t offset;
    NativeWorldVertexTypeDX11 type;
    NativeWorldSemanticDX11 semantic;
    std::uint8_t semantic_index;
};
struct NativeWorldVertexLayoutDX11
{
    const NativeWorldVertexElementDX11* elements;
    std::uint32_t element_count;
    std::uint32_t stride;
};
// Literal FLOD::_hw: 76 bytes, including the two source normals even though
// lod.vs does not consume them. Packed colors retain D3DCOLOR byte ordering.
NativeWorldVertexLayoutDX11 NativeWorldLodLayoutDX11();

enum class NativeWorldAlbedoDX11 : std::uint32_t
{
    MixedRGBA8,       // SoC mrtmixdepth: P16F, N16F, color8.
    FullRGBA16,       // !mrtmixdepth && fp16_blend: color16F.
    TransferRGBA8     // !mrtmixdepth && !fp16_blend: temporary16F -> color8.
};
enum class NativeWorldSkinDX11 : std::int32_t { Software = -1, Rigid = 0, OneBone = 1, TwoBones = 2 };
enum class NativeWorldMapDX11 : std::uint32_t { Discard, NoOverwrite };
enum class NativeWorldSurfacePhaseDX11 : std::uint32_t { Emissive, Forward, Distortion, Wallmarks };
enum class NativeWorldScreenEquationDX11 : std::uint32_t { None, Modulate, Modulate2X, Modulate4X, Wallmark };

struct NativeWorldPassStateDX11
{
    bool depth_test, depth_write, blend, alpha_test;
    // Values are source comparison/blend/cull enums, never native GPU handles.
    std::uint32_t depth_function, source_blend, destination_blend, blend_operation;
    std::uint32_t alpha_function, alpha_reference, cull, color_write_mask;
};
struct NativeWorldSamplerDX11
{
    std::uint32_t address_u, address_v, address_w;
    std::uint32_t min_filter, mip_filter, mag_filter;
};

struct NativeWorldProgramDescDX11
{
    // Literal SoC program names, without .vs/.ps. Unsupported names fail explicitly.
    const char* vertex_shader;
    const char* pixel_shader;
    NativeWorldSkinDX11 skin;
    bool static_sun;
    bool force_gloss;
    float force_gloss_value;
    NativeWorldPassStateDX11 state;
    NativeWorldSamplerDX11 samplers[16];
    bool hardware_shadow=true;
    NativeWorldScreenEquationDX11 screen=NativeWorldScreenEquationDX11::None;
    bool fog=false,lighting=false;
    native_water::Profile water_profile = native_water::Profile::Generic;
};

enum class NativeWorldTextureSlotDX11 : std::uint32_t
{
    Base, Bump, BumpX, Detail, BumpDetail, Hemi, Mask,
    DetailR, DetailG, DetailB, DetailA, NormalR, NormalG, NormalB, NormalA, Lightmap, Count
};
struct NativeWorldTexturesDX11
{
    // Borrowed core references for this draw; owner calls PrepareTexture first.
    // Missing source textures remain null, with no white/checker substitution.
    NativeTextureDX11* slots[static_cast<std::uint32_t>(NativeWorldTextureSlotDX11::Count)];
    std::uint32_t continual_time;
};

struct alignas(16) NativeWaterSurfaceLightDX11
{
    float sky_color[4], sky_rotation[4];
    float torch_position_range[4], torch_direction_cos[4], torch_color[4];
    float weather[4], wave_phase[4];
    native_water::GpuStepRipples steps;
};
static_assert(sizeof(NativeWaterSurfaceLightDX11)==112+sizeof(native_water::GpuStepRipples),"WaterSurfaceLight cbuffer layout");

struct NativeWaterSurfaceLightSourceDX11
{
    struct Key { std::uint32_t frame; const void* view_owner; float time; };
    Key (*key)();
    void (*read)(NativeWaterSurfaceLightDX11&);
    const float* weather;
    const float* wave_phase;
    const unsigned* rain_epoch;
    const native_water::StepRipples* steps;
};

struct alignas(16) NativeWorldConstantsDX11
{
    // Row-major shader rows. Convert engine Fmatrix explicitly at the caller.
    float world[12], view[12], projection[16], world_view[12], view_projection[16], world_view_projection[16];
    float timers[4], fog_plane[4], fog_params[4], fog_color[4];
    float sun_color[4], sun_direction_world[4], sun_direction_eye[4], hemi_color[4], ambient[4];
    float eye_position[4], eye_direction[4], eye_normal[4], detail[4], material[4];
    float tree_transform[12], tree_view_transform[12], tree_consts[4], tree_scale[4], tree_bias[4], tree_wind[4], tree_wave[4], tree_sun[4];
    // Filled by Begin/Draw from actual target dimensions, not an artistic parameter.
    float raster[4];
    // x: tracked object film + 1; y: current view owner's film + 1 (0 if unavailable).
    float native_wetness[4];
    NativeHudRainSamples hud_rain;
};
static_assert(offsetof(NativeWorldConstantsDX11, hud_rain) ==
    offsetof(NativeWorldConstantsDX11, native_wetness) + 16, "HUD rain constants offset");

struct NativeWorldDrawDX11
{
    NativeWorldVertexBufferDX11* vertices;
    NativeWorldIndexBufferDX11* indices;
    NativeWorldProgramDX11* program;
    std::int32_t base_vertex;
    std::uint32_t first_index, index_count;
    const NativeWorldConstantsDX11* constants;
    const float* bone_rows; // Exactly three float4 rows per source bone; no added normalization.
    std::uint32_t bone_row_count;
    NativeWorldTexturesDX11 textures;
    bool skinned=false; // CPU skin format, including software and rigid bone skinning.
    // Rain-only stencil metadata: foliage bit4, immutable flow-speed class bits5..7.
    std::uint32_t rain_surface_flags=0;
};

// Owns DX11 geometry/program/target objects. Selection, LOD and draw ordering
// remain explicit caller responsibilities; this service never sorts commands.
class NativeWorldGeometryDX11
{
public:
    struct Stencil
    {
        // Literal source comparison and operation values; no GPU objects.
        bool enabled=false;
        std::uint32_t function=8,reference=0,read_mask=255,write_mask=0;
        std::uint32_t fail=1,depth_fail=1,pass=1;
    };
    struct SurfacePass
    {
        NativeWorldSurfacePhaseDX11 phase=NativeWorldSurfacePhaseDX11::Forward;
        // Borrowed for BeginSurfacePass..EndSurfacePass; this owner never clears
        // or releases these views. Caller owns their resource lifetime.
        ID3D11RenderTargetView* colors[3]={};
        ID3D11DepthStencilView* depth=nullptr;
        std::uint32_t target_width=0,target_height=0;
        std::uint32_t x=0,y=0,width=0,height=0;
        std::uint32_t cull=3,color_write_mask=15;
        Stencil stencil;
    };
    struct ShadowPass
    {
        ID3D11RenderTargetView* colors[3]={};
        ID3D11DepthStencilView* depth=nullptr;
        std::uint32_t target_width=0,target_height=0;
        std::uint32_t x=0,y=0,width=0,height=0;
        std::uint32_t cull=3,color_write_mask=0;
        // Independent volume shadows keep two-sided culling across nested draws.
        bool fixed_cull=false;
        // Push sloping casters away from the near sun PCF footprint. The near
        // orthographic projection spans roughly 1 km along the light axis.
        bool near_sun_pcf_bias=false;
        static constexpr float NearSunSlopeBias = 2.25f;
        static constexpr float NearSunDepthBiasClamp = .0005f;
    };
    struct SubmissionStats
    {
        std::uint64_t draws=0, constant_uploads=0, bone_uploads=0;
        std::uint64_t vertex_buffer_binds=0, index_buffer_binds=0, layout_binds=0;
        std::uint64_t shader_binds=0, constant_buffer_binds=0, resource_binds=0, sampler_binds=0;
        std::uint64_t pipeline_state_binds=0, target_binds=0, viewport_binds=0;
        std::uint64_t shader_compiles=0, vertex_shader_creates=0, pixel_shader_creates=0, layout_creates=0;
        std::uint64_t rain_classification_clears=0;
        std::uint64_t vertex_discard_maps=0, vertex_no_overwrite_maps=0;
    };
    struct Targets
    {
        ID3D11ShaderResourceView* position;
        ID3D11ShaderResourceView* normal;
        ID3D11ShaderResourceView* albedo;
        ID3D11ShaderResourceView* depth;
        ID3D11RenderTargetView* position_target;
        ID3D11RenderTargetView* normal_target;
        ID3D11RenderTargetView* albedo_target;
        ID3D11DepthStencilView* depth_target;
        std::uint32_t width, height;
        NativeWorldAlbedoDX11 profile;
        ID3D11DepthStencilView* depth_read_only;
        ID3D11ShaderResourceView* stencil; // X24_TYPELESS_G8_UINT; class bits are temporary until lighting.
        ID3D11ShaderResourceView* object_wetness=nullptr; // R16F; original G-buffer channels remain intact.
    };
    NativeWorldGeometryDX11(NativeDeviceDX11&, NativeRenderResourcesDX11&);
    ~NativeWorldGeometryDX11();
    NativeWorldGeometryDX11(const NativeWorldGeometryDX11&) = delete;
    NativeWorldGeometryDX11& operator=(const NativeWorldGeometryDX11&) = delete;

    HRESULT CreateVertexBuffer(const void* bytes, std::size_t byte_count, const NativeWorldVertexLayoutDX11&, NativeWorldVertexBufferDX11*&, bool dynamic = false);
    HRESULT CreateDynamicVertexBuffer(std::size_t byte_count, const NativeWorldVertexLayoutDX11&, NativeWorldVertexBufferDX11*&);
    // A layout view shares one dynamic physical allocation and its map state.
    // The view has floor(byte_count / stride) vertices and no copied storage.
    HRESULT CreateVertexBufferView(NativeWorldVertexBufferDX11&, const NativeWorldVertexLayoutDX11&, NativeWorldVertexBufferDX11*&);
    // Returns the requested byte slice of a mapped dynamic buffer. The caller
    // owns NO_OVERWRITE lifetime correctness and must Unmap before any Draw.
    HRESULT MapVertexBuffer(NativeWorldVertexBufferDX11&, std::size_t byte_offset, std::size_t byte_count, NativeWorldMapDX11, void*&);
    HRESULT UnmapVertexBuffer(NativeWorldVertexBufferDX11&);
    // Native GPU service boundary only. Null for foreign or currently mapped storage.
    ID3D11Buffer* BorrowedIndexBuffer(const NativeWorldIndexBufferDX11&) const;
    ID3D11Buffer* BorrowedVertexBuffer(const NativeWorldVertexBufferDX11&) const;
    HRESULT UpdateVertexBuffer(NativeWorldVertexBufferDX11&, const void* bytes, std::size_t byte_count);
    HRESULT CreateIndexBuffer(const std::uint16_t* indices, std::uint32_t count, NativeWorldIndexBufferDX11*&);
    HRESULT CreateProgram(const NativeWorldProgramDescDX11&, NativeWorldVertexBufferDX11&, NativeWorldProgramDX11*&);
    // Borrowed by the forward, lighting and environment passes until the next rain-map write.
    struct WaterRainView {
        static constexpr unsigned ForwardSlot=10, LightingSlot=18, SamplerSlot=10, ConstantsSlot=6;
        ID3D11ShaderResourceView* depth=nullptr;
        ID3D11SamplerState* sampler=nullptr;
        ID3D11Buffer* projection=nullptr;
    };
    void SetWaterRainView(WaterRainView view);
    WaterRainView BorrowedWaterRainView() const;
    struct ShoreMapView {
        static constexpr unsigned LightingTextureSlot=17, LightingConstantsSlot=5;
        ID3D11ShaderResourceView* distance;
        ID3D11Buffer* world_to_uv;
    };
    // Level-owned resources; borrow only for the current draw.
    ShoreMapView BorrowedLevelShoreMap() const;
    HRESULT SetLevelShoreMap(const std::uint8_t* distances, unsigned width, unsigned height, const float (&world_to_uv)[4]);
    void SetWaterSurfaceLightSource(NativeWaterSurfaceLightSourceDX11);
    void InvalidateWaterSurfaceLight();
    void ReleaseLevelShoreMap();
    void SetWaterDirectView(const NativeWaterDirectViewDX11&);
    void SetWaterReflectionSource(ID3D11ShaderResourceView* radiance_depth, ID3D11ShaderResourceView* exposure);
    void DestroyVertexBuffer(NativeWorldVertexBufferDX11*&);
    void DestroyIndexBuffer(NativeWorldIndexBufferDX11*&);
    void DestroyProgram(NativeWorldProgramDX11*&);
    std::uint32_t ActiveTextureMask(const NativeWorldProgramDX11&) const;
    // Original SoC constant-table stage for CPU texture-list ordering.
    // UINT32_MAX means inactive/invalid; this never changes native binding slots.
    std::uint32_t SourceSamplerStage(const NativeWorldProgramDX11&, std::uint32_t native_slot) const;
    bool UsesDetailParameters(const NativeWorldProgramDX11&) const;

    HRESULT Resize(std::uint32_t width, std::uint32_t height, NativeWorldAlbedoDX11);
    void ReleaseTargets();
    Targets BorrowedTargets() const;
    // Actual phase_scene MRT, including the source temporary16F color target.
    // BorrowedTargets remains the finalized G-buffer interface for combine.
    ID3D11RenderTargetView* BorrowedSceneColorTarget(std::uint32_t index) const;
    HRESULT PrepareScene(bool rain_classification=false); // Clear depth1/stencil0 only; no color clear.
    bool RainClassificationEnabled() const; // Snapshot from PrepareScene, shared with Details.
    HRESULT ClearRainClassification(); // Restore geometry1/sky0 before any lighting, including dry frames.
    HRESULT BeginScene(std::uint32_t anisotropy, float mip_bias);
    // Source split-scene interruption: disable aniso, keep intermediate color
    // and depth contents. BeginScene resumes; only final EndScene transfers.
    HRESULT SuspendScene();
    HRESULT BeginShadowPass(const ShadowPass&,std::uint32_t anisotropy,float mip_bias);
    HRESULT BeginSurfacePass(const SurfacePass&,std::uint32_t anisotropy,float mip_bias);
    HRESULT EndSurfacePass();
    HRESULT EndShadowPass();
    // In-place source phase_smap_*_tsh transition. Keep current targets,
    // viewport, matrices and effective cull (including particle restoration).
    HRESULT SetShadowColorWriteMask(std::uint32_t mask);
    void SetHudHbaoTarget(ID3D11RenderTargetView* target); // Borrowed for the deferred HUD draw.
    HRESULT SetDepthRange(float minimum, float maximum); // Source rmNear/rmFar/rmNormal.
    struct SunContactRegion
    {
        ID3D11RenderTargetView* edges=nullptr;
        RECT bounds={};
        float zoom=1,offset_x=0,offset_y=0;
    };
    HRESULT PrepareSunContactEdges();
    void SetSunContactTarget(ID3D11DepthStencilView*, const SunContactRegion&);
    HRESULT Draw(const NativeWorldDrawDX11&);
    HRESULT DrawTriangleStrip(const NativeWorldDrawDX11&);
    // Non-indexed TRIANGLELIST. Index fields and base_vertex are unused.
    HRESULT DrawVertices(const NativeWorldDrawDX11&,std::uint32_t vertex_count,std::uint32_t first_vertex);
    HRESULT EndScene();
    // Call after any external context/pipeline mutation. Private CB contents
    // remain valid; the next Draw restores all owned world bindings/viewport.
    void InvalidateBindings();
    // Source portal restoration changes only cull, preserving current native
    // raster fields. No draw/target/matrix mutation or borrowed legacy state.
    HRESULT CurrentSourceCull(std::uint32_t& cull) const;
    HRESULT RestoreSourceCull(std::uint32_t cull);
    SubmissionStats ReadSubmissionStats() const;
    void ResetSubmissionStats();
    const char* LastDiagnostic() const;

private:
    HRESULT DrawImpl(const NativeWorldDrawDX11&,bool indexed,std::uint32_t vertex_count,std::uint32_t first_vertex,bool strip=false);
    struct Impl;
    Impl* impl_;
};
