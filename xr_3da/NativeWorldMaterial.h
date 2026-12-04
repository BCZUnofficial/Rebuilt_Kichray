#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// CPU material descriptions. They contain neither GPU objects nor recorded
// graphics API calls. Native renderers compile these explicit source recipes.
namespace native_world_material
{
enum class Kind { Flat, LightmappedAref, VertexAref, Model, Terrain, Tree,
                  Detail, EnvironmentModel, EnvironmentLightmapped, ScreenSet, Particle };
enum class Address : std::uint32_t { Wrap=1, Mirror=2, Clamp=3 };
enum class Filter : std::uint32_t { None=0, Point=1, Linear=2, Anisotropic=3 };
enum class Blend : std::uint32_t { Zero=1, One=2, SourceColor=3, InverseSourceColor=4,
    SourceAlpha=5, InverseSourceAlpha=6, DestinationAlpha=7, InverseDestinationAlpha=8,
    DestinationColor=9, InverseDestinationColor=10, SourceAlphaSaturate=11 };

struct Description
{
    Kind kind=Kind::Flat;
    std::uint32_t priority=1;
    bool strict_sorting=false;
    bool alpha_blend=false;
    std::uint32_t alpha_ref=0;
    bool object_lod=false;
    std::uint32_t particle_blend=0;
    bool particle_clamp=true;
    std::uint32_t screen_blend=0;
    bool screen_clamp=true, screen_ztest=false, screen_zwrite=false;
    bool screen_lighting=false, screen_fog=false;
    std::string base_texture="$base0";
    std::string base_matrix="$null";
    std::string second_texture="$null";
    std::string terrain_r="detail\\detail_grnd_grass";
    std::string terrain_g="detail\\detail_grnd_asphalt";
    std::string terrain_b="detail\\detail_grnd_earth";
    std::string terrain_a="detail\\detail_grnd_yantar";
};

struct TextureInfo
{
    std::string bump;
    std::string detail;
    bool detail_diffuse=false, detail_bump=false;
    float detail_scale=1.0f;
    float material=1.0f;
};
class TextureLookup
{
public:
    virtual ~TextureLookup() {}
    virtual TextureInfo Describe(const std::string& source_name) const=0;
};

struct Sampler
{
    std::string name, texture;
    Address address=Address::Wrap;
    Filter min_filter=Filter::Linear, mip_filter=Filter::Linear, mag_filter=Filter::Linear;
    bool projective=false;
};
struct State
{
    bool fog=false, z_test=true, z_write=true, blend=false, alpha_test=false, lighting=false;
    Blend blend_source=Blend::One, blend_destination=Blend::Zero;
    std::uint32_t alpha_ref=0;
};
// Semantic compiler operations, in source call order. Lua can rewrite states
// after begin or assign more than one texture to the same sampler. Final
// fields alone cannot represent source resource identity in those cases.
struct SourceOperation
{
    enum Kind { Begin, Depth, BlendMode, AlphaTest, LightFog, SamplerDefaults,
        SamplerTexture, SamplerAddress, SamplerProjective, SamplerMin, SamplerMip, SamplerMag };
    Kind kind;
    std::uint32_t sampler=0, a=0, b=0, c=0;
    std::string texture;
};
struct Pass
{
    std::string vertex_shader, pixel_shader;
    // Source screen material equations are a distinct forward surface. They
    // must never be substituted by a deferred/G-buffer material.
    enum class ScreenEquation { None, Modulate, Modulate2X, Modulate4X, Wallmark };
    ScreenEquation screen=ScreenEquation::None;
    std::string screen_matrix;
    State state;
    // Preserve recipe order. Only samplers present in the compiled program are
    // instantiated, exactly as source CBlender_Compile::i_Sampler does.
    std::vector<Sampler> samplers;
    // Empty for the fixed C++ recipes whose call order is unambiguous. Script
    // recipes retain this independent CPU description, never API objects.
    std::vector<SourceOperation> source_operations;
};
struct Element
{
    std::uint32_t priority=1;
    bool strict_sorting=false, emissive=false, distortion=false, wallmark=false;
    float detail_scale=1.0f;
    std::string detail_identity;
    std::vector<Pass> passes;
};
struct Material { Element elements[6]; };
struct Options { bool hardware_shadow=true; };

// Shaders.xr stores repeated property labels (base/second texture both "Name").
// Decode in source order; a name-keyed dictionary would lose that distinction.
bool DecodeDescription(const void* bytes, std::size_t size, Description&, std::string& error);
bool Compile(const Description&, const std::vector<std::string>& textures,
             const TextureLookup&, const Options&, Material&, std::string& error);
// Collision-free content keys, for interning native identities before submit.
// They are not a replacement for source hierarchy/SSA sorting.
std::string StateKey(const State&);
std::string SamplerKey(const std::vector<Sampler>&);
}
