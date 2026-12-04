#pragma once
#include <cstdint>

// CPU layout contract for the selected SoC R2 D3DX texture-loading path.
// This module owns no device, allocation, pixel codec or legacy resource.
namespace native_texture_source
{
struct Layout
{
    std::uint32_t width, height, mips;
};
struct Limits
{
    // The selected source profile exposes power-of-two maximum dimensions.
    std::uint32_t width, height, cube;
};
struct Input
{
    // Image-info values, before D3DX_DEFAULT normalization; mips must be > 0.
    Layout file;
    std::uint32_t requested_skip;
    bool block_compressed;
    bool cube;
};
struct Plan
{
    Layout file;
    // SYSTEMMEM for 2D; the direct managed load for a cube.
    Layout initial;
    // TW Reduce output, before the destination's requirements are applied.
    Layout requested;
    // Public texture dimensions come from this actual final resource.
    Layout final;
    std::uint32_t requested_skip, applied_skip, faces;
    bool uses_tw;
};
struct Copy
{
    std::uint32_t source_mip, destination_mip;
    Layout source, destination;
};

// D3DX_DEFAULT initial dimensions round up to powers of two; this is NOT
// DEFAULT_NONPOW2. Then apply source format/device requirements and mip clamp.
// False means unsupported/invalid metadata, never an invented fallback image.
bool Build(const Input& input, const Limits& limits, Plan& result);

// Literal requirements used by TW's explicit-dimension D3DXCreateTexture.
// A zero requested mip count requests the complete chain, as in D3DX.
bool Requirements(const Layout& requested, bool block_compressed,
    std::uint32_t maximum_width, std::uint32_t maximum_height, Layout& result);

bool Mip(const Layout& image, std::uint32_t index, Layout& result);
// Iteration 0 is the last source/destination mip: source TW copies backwards.
// Cubes have no TW copy sequence and return false.
bool ReverseCopy(const Plan& plan, std::uint32_t iteration, Copy& result);

// Source diagnostic calculation, including its final-single-mip exception.
// This is not the actual allocation size. Cube passes skip=0 in Texture.cpp.
std::uint32_t SourceMemoryBytes(std::uint32_t requested_skip,
    std::uint32_t final_mips, std::uint32_t original_file_bytes);
}
