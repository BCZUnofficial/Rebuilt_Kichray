#pragma once
#include <windows.h>
#include <cstdint>

class NativeDeviceDX11;
class NativeWorldGeometryDX11;
class NativeWorldVertexStreamDX11;
struct ID3D11ShaderResourceView;
struct ID3D11RenderTargetView;
struct ID3D11DepthStencilView;
namespace native_rain { struct LensDropSprite; struct LensDropLight; }

// Independent SoC combine/bloom/luminance owner. No engine/D3D9 resources.
// All input/output views are borrowed for the current call/frame only.
class NativeWorldCombineDX11
{
public:
    struct Options
    {
        bool static_sun = false, super_specular = false, gamma_22 = false;
        bool force_gloss = false, motion_blur = false, fp16_filter = true;
        bool vertex_tonemap = true; // Source USE_VTF; both source routes retained.
        float force_gloss_value = 0;
    };
    struct Frame
    {
        std::uint32_t frame = 0;
        float time_delta = 0;
        // Raw CurrentEnv values, plus the original explicit console controls.
        float ambient[3] = {}, sky_color[3] = {}, environment_weight = 0;
        float fog_color[3] = {}, fog_parameters[4] = {};
        float ambient_scale = 1, hemisphere_scale = 1;
        float sun_color[4] = {}, sun_direction_eye[4] = {}, material = 0;
        // Row-major shader matrices: explicit conversion is the engine's job.
        float inverse_view[16] = {}, projection[16] = {}, view_projection[16] = {};
        float motion_blur = .5f;
        float mip_bias = 0; // Source r2_tf_mipbias, inherited by every sampler.
        bool antialias = false, fast_bloom = false, tonemap = false;
        bool menu_postprocess = false;
        bool water_reflections = false;
        // Initial values are literal xrRender_console.cpp defaults. The engine
        // host still supplies its current controls/flags on every frame.
        float aa_barrier[3] = {.8f,.1f,0}, aa_weights[3] = {.25f,.25f,0}, aa_kernel = .5f;
        float bloom_threshold = .3f, bloom_speed = 10;
        float bloom_kernel_b = .7f, bloom_kernel_g = 3.3f, bloom_kernel_scale = 1;
        float tonemap_adaptation = 5, tonemap_amount = .5f;
        float tonemap_middlegray = .25f, tonemap_low_luminance = .001f;
    };
    struct Inputs
    {
        ID3D11ShaderResourceView* position = nullptr;
        ID3D11ShaderResourceView* opaque_depth = nullptr;
        ID3D11ShaderResourceView* normal = nullptr;
        ID3D11ShaderResourceView* albedo = nullptr;
        ID3D11ShaderResourceView* accumulator = nullptr;
        ID3D11ShaderResourceView* material = nullptr; // Original material 3D LUT.
        ID3D11ShaderResourceView* environment[2] = {};
        ID3D11ShaderResourceView* puddle_layer = nullptr; // Optional current-frame rain layer.
        ID3D11DepthStencilView* depth_stencil = nullptr;
    };
    struct Views
    {
        ID3D11ShaderResourceView* low = nullptr;
        ID3D11ShaderResourceView* high_or_distortion = nullptr;
        ID3D11ShaderResourceView* bloom = nullptr;
        ID3D11ShaderResourceView* tonemap_current = nullptr;
        ID3D11ShaderResourceView* tonemap_previous = nullptr;
        ID3D11RenderTargetView* low_target = nullptr;
        ID3D11RenderTargetView* high_target = nullptr;
        ID3D11RenderTargetView* hbao_target = nullptr;
        std::uint32_t width = 0, height = 0;
    };
    struct Statistics
    {
        std::uint64_t draws = 0, shader_compiles = 0, constant_uploads = 0;
        std::uint64_t luminance_updates = 0, completed_frames = 0;
    };
    NativeWorldCombineDX11(NativeDeviceDX11&,NativeWorldGeometryDX11&,NativeWorldVertexStreamDX11&);
    ~NativeWorldCombineDX11();
    NativeWorldCombineDX11(const NativeWorldCombineDX11&) = delete;
    NativeWorldCombineDX11& operator=(const NativeWorldCombineDX11&) = delete;
    HRESULT Initialize(const Options&);
    HRESULT SetMipBias(float source_bias); // Preserves every other sampler state.
    HRESULT Resize(std::uint32_t width, std::uint32_t height);
    // Native D3D row-vector projection used to draw this G-buffer. S_FALSE means no AO for this frame.
    HRESULT PrepareHbao(std::uint32_t frame, const float (&projection)[4][4], float radius, float intensity);
    void ReleaseHbaoTargets();
    void ReleaseTargets();
    void Destroy();

    // Begin binds the two BGRA8 targets and depth-disabled sky state. Publish
    // BorrowedViews().tonemap_current to $user$tonemap BEFORE RenderSky.
    HRESULT Begin(const Frame&, const Inputs&);
    // Host calls actual RenderSky between Begin and Deferred (no fake clear).
    HRESULT Deferred(); // Source stencil >=1, inverse-source-alpha MRT blend.
    HRESULT BindForward(); // Low only: actual clouds/forward/PP-UI follow here.
    HRESULT Bloom(); // Build -> luminance64/8/1 -> source fast/slow filter.
    HRESULT BindDistortion(); // Optional: clears mask 127,127,0,127; host draws.
    HRESULT Final(ID3D11RenderTargetView* output, const native_rain::LensDropSprite* drops = nullptr,
        const native_rain::LensDropLight* lights = nullptr, unsigned drop_count = 0); // AA/NAA, distortion, mblur and camera rain.
    // Host draws actual flares, then optional complex PP after Final.
    // A non-neutral complex-PP request must be implemented by that host; this
    // owner never silently replaces it with the neutral final pass.
    HRESULT End(); // Source parity pair swap only after all successful phases.
    void Abort(); // Unbind borrowed inputs without committing exposure history.
    Views BorrowedViews() const;
    Statistics ReadStatistics() const;
    void ResetStatistics();
    const char* LastDiagnostic() const;
private:
    struct Impl;
    Impl* impl_;
};
