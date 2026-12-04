#pragma once
#include "NativeWorldGeometryDX11.h"
#include "NativeLevelWaterViewDX11.h"
#include <vector>
namespace native_rain { struct WaterTriangle; }

// R4-only rain exposure and wet G-buffer layer. No solar/legacy dependencies.
class NativeWorldRainDX11
{
public:
    static constexpr unsigned ShadowSize = 2048;
    static constexpr float MinPuddleWater = .001f;
    struct Frame
    {
        // Row-major matrices for HLSL mul(matrix, column_vector).
        float eye_to_world[16] = {}, eye_to_rain[16] = {}, world_to_eye[16] = {};
        float wetness = 0, rain_density = 0, time = 0;
        float puddle_water = 0;
        float fade_start = 40, fade_end = 55, depth_bias = 0;
        float receiver_offset = .0625f; // One rain texel in world metres, along original normal XZ.
        float wind[2] = {}; // World XZ weather velocity in metres/second; shader limits drop drift.
        float projection[4] = {}; // invScaleXY, perspective Z coefficients; zero keeps special-camera UV fallback.
        std::uint32_t frame_id = 0; // CPU publication stamp; not part of the shader CB.
        bool object_wetness_active = false; // Retained objects can outlive the global wet film.
    };
    struct Statistics
    {
        unsigned shadow_creates = 0, layer_creates = 0, shader_compiles = 0;
        unsigned shadow_clears = 0, patch_draws = 0, apply_draws = 0;
    };
    explicit NativeWorldRainDX11(NativeDeviceDX11&);
    ~NativeWorldRainDX11();
    // Unbinds SRVs and clears the rain caster map before film or water impacts are drawn.
    HRESULT PrepareShadow();
    ID3D11DepthStencilView* BorrowedShadowTarget() const;
    NativeWorldGeometryDX11::WaterRainView WaterExposure(const float (&projection)[8]);
    HRESULT Apply(const Frame&, const NativeWorldGeometryDX11::Targets&, ID3D11ShaderResourceView* splash_atlas,
        ID3D11ShaderResourceView* flowing);
    // Invalidate before the frame's rain off/dry guards. Never expose stale wetness.
    void InvalidateCoat();
    HRESULT SetLevelWater(const std::vector<native_rain::WaterTriangle>& water,
                          const std::vector<native_rain::WaterTriangle>& bed);
    void ReleaseLevelWater();
    bool StepWaterHeight(float x,float y,float z,float& surfaceY) const;
    NativeLevelWaterViewDX11 BorrowedLevelWater() const;
    ID3D11ShaderResourceView* BorrowedCoat(std::uint32_t frame_id, unsigned width, unsigned height) const;
    ID3D11ShaderResourceView* BorrowedPuddleLayer(std::uint32_t frame_id, unsigned width, unsigned height) const;
    void ReleaseTargets();
    const char* LastDiagnostic() const;
    Statistics ReadStatistics() const;
private:
    struct Impl; Impl* impl_;
    NativeWorldRainDX11(const NativeWorldRainDX11&) = delete;
    NativeWorldRainDX11& operator=(const NativeWorldRainDX11&) = delete;
};
