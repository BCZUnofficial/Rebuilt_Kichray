#pragma once

// Immutable CPU data read from the SoC OGF/level formats. This header has no
// graphics API dependency; GPU owners consume the original bytes explicitly.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace native_model
{
struct Bytes { const std::uint8_t* data = nullptr; std::size_t size = 0; };
enum class VertexType : std::uint8_t
{
    Float1, Float2, Float3, Float4, ColorBGRA8, UByte4, Short2, Short4,
    UByte4N, Short2N, Short4N, UShort2N, UShort4N, UDec3, Dec3N, Half2, Half4
};
enum class Semantic : std::uint8_t
{
    Position, BlendWeight, BlendIndices, Normal, PointSize, Texcoord,
    Tangent, Binormal, TessFactor, PositionT, Color, Fog, Depth, Sample
};
struct VertexElement
{
    std::uint16_t stream, offset;
    VertexType type;
    std::uint8_t method;
    Semantic semantic;
    std::uint8_t index;
};
struct VertexBuffer
{
    std::vector<VertexElement> declaration; // Source order, excluding END.
    std::uint32_t stride = 0, count = 0;
    std::vector<std::uint8_t> bytes;
};
struct IndexBuffer { std::vector<std::uint16_t> indices; };
struct SlideWindow { std::uint32_t offset; std::uint16_t triangles, vertices; };
struct SlideWindows
{
    std::uint32_t reserved[4] = {};
    std::vector<SlideWindow> windows;
};
struct GeometryBank
{
    std::vector<std::shared_ptr<const VertexBuffer>> vertices;
    std::vector<std::shared_ptr<const IndexBuffer>> indices;
    std::vector<std::shared_ptr<const SlideWindows>> slide_windows;
};
struct Mesh
{
    std::shared_ptr<const VertexBuffer> vertices;
    std::shared_ptr<const IndexBuffer> indices;
    std::uint32_t first_vertex = 0, vertex_count = 0;
    std::uint32_t first_index = 0, index_count = 0, primitive_count = 0;
};
struct Float3 { float x, y, z; };
struct Bounds { Float3 minimum{}, maximum{}, center{}; float radius = 0; };
struct TreeData
{
    float transform[16] = {};
    float scale[5] = {}, bias[5] = {}; // RGB, hemi, sun; source Load multiplies by .5.
};
struct LodVertex
{
    Float3 position;
    float uv[2];
    std::uint32_t rgb_hemi;
    std::uint8_t sun, padding[3]; // Preserve authored padding too.
};
struct LodFacet { LodVertex vertices[4]; Float3 normal; };
enum class SkinMode : std::int32_t { Software = -1, Single = 0, OneBone = 1, TwoBones = 2 };
struct SkinData
{
    std::uint32_t format = 0, count = 0;
    std::vector<std::uint8_t> source_vertices; // Original 60B/64B records.
    std::vector<std::uint16_t> bones_used; // Runtime BonesUsed rule, source insertion order.
    SkinMode mode = SkinMode::Software;
    std::uint16_t single_bone = 0, bone_count = 0;
};
struct VisualData
{
    std::uint8_t type = 0;
    std::uint16_t material_id = 0;
    Bounds bounds;
    bool texture_override = false;
    std::string texture, shader;
    Mesh mesh, fast_mesh;
    bool has_mesh = false, has_fast_mesh = false;
    std::shared_ptr<const SlideWindows> slides, fast_slides;
    bool linked_children = false;
    std::vector<std::uint32_t> child_ids;
    std::vector<VisualData> children;
    TreeData tree;
    LodFacet facets[8] = {};
    float lod_factor = 1.f;
    SkinData skin;
    std::string skeleton_lod;
};
struct MaterialName { std::string encoded, shader, textures; };
struct LevelData
{
    std::vector<MaterialName> materials;
    std::vector<VisualData> visuals;
};
struct DecodeOptions
{
    // Same source decision parameter as (VS constant registers - 22) / 3.
    // Explicit caller profile: independent native code never queries legacy HW.
    std::uint16_t hardware_bones = 78;
    bool editor = false;
    // VFS already decompresses archive files. Compressed *nested chunks* use
    // the engine's LZHUF decoder via this optional callback; never guessed.
    bool (*decompress_chunk)(Bytes, std::vector<std::uint8_t>&, void*) = nullptr;
    void* decompress_context = nullptr;
};

// All entry points are transactional: failed decoding leaves output unchanged.
bool DecodeGeometry(Bytes, GeometryBank&, std::string& error, const DecodeOptions& = {});
bool DecodeVisual(Bytes, const GeometryBank* normal, const GeometryBank* alternative,
                  VisualData&, std::string& error, const DecodeOptions& = {});
bool DecodeLevel(Bytes, const GeometryBank& normal, const GeometryBank& alternative,
                 LevelData&, std::string& error, const DecodeOptions& = {});
bool DecodeLevelMaterials(Bytes, std::vector<MaterialName>&, std::string& error,
                          const DecodeOptions& = {});
bool DecodeFVF(std::uint32_t, std::vector<VertexElement>&, std::uint32_t& stride, std::string& error);
// Exact SoC hardware source packing, including normalize_safe and quantization.
// Software mode deliberately has no static packed buffer: current pose is required.
bool PackHardwareSkin(const SkinData&, VertexBuffer&, std::string& error);
}
