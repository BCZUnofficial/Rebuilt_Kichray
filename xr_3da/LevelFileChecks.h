#pragma once

#include "xrLevel.h"
#include <float.h>

namespace level_file
{
// The native readers consume these disk records directly. In particular,
// the fourth triangle word stores the material, flags and sector on both ABIs.
static_assert(sizeof(hdrCFORM) == 36 && sizeof(Fvector) == 12, "CFORM disk layout");
static_assert(sizeof(hdrNODES) == 56 && sizeof(NodeCompressed) == 21, "AI disk layout");
constexpr size_t triangle_bytes = 16;

inline const char* level(IReader& reader)
{
    reader.rewind();
    while (reader.elapsed()) {
        if (reader.elapsed() < 8) return "Truncated level chunk table";
        reader.advance(sizeof(u32));
        const u32 length = reader.r_u32();
        if (length > static_cast<u32>(reader.elapsed())) return "Truncated level chunk table";
        reader.advance(length);
    }
    hdrLEVEL header;
    if (!reader.r_chunk_safe(fsL_HEADER, &header, sizeof(header))) return "Invalid level header";
    if (header.XRLC_version != XRCL_PRODUCTION_VERSION) return "Unsupported level version";
    return nullptr;
}

inline const char* cform(const void* bytes, size_t length, hdrCFORM& header)
{
    if (!bytes || length < sizeof(header)) return "Truncated level.cform header";
    memcpy(&header, bytes, sizeof(header));
    if (header.version != CFORM_CURRENT_VERSION) return "Unsupported level.cform version";
    // MODEL::build_data needs at least four vertices and two triangles.
    if (header.vertcount < 4 || header.facecount < 2) return "Insufficient level.cform geometry";
    const u64 triangle_offset = sizeof(header) + u64(header.vertcount) * sizeof(Fvector);
    const u64 required = triangle_offset + u64(header.facecount) * triangle_bytes;
    if (required > length) return "Truncated level.cform geometry";
    const u8* face = static_cast<const u8*>(bytes) + static_cast<size_t>(triangle_offset);
    for (u32 i = 0; i < header.facecount; ++i, face += triangle_bytes) {
        u32 vertex[3];
        memcpy(vertex, face, sizeof(vertex));
        if (vertex[0] >= header.vertcount || vertex[1] >= header.vertcount || vertex[2] >= header.vertcount)
            return "Invalid level.cform vertex index";
    }
    return nullptr;
}

inline const char* ai(const void* bytes, size_t length)
{
    if (!bytes || length < sizeof(hdrNODES)) return "Truncated level.ai header";
    hdrNODES header;
    memcpy(&header, bytes, sizeof(header));
    if (header.version != XRAI_CURRENT_VERSION) return "Unsupported level.ai version";
    if (!header.count || header.count > (length - sizeof(header)) / sizeof(NodeCompressed))
        return "Invalid level.ai node count";
    if (!_finite(header.size) || header.size <= 0.f) return "Invalid level.ai cell size";
    return nullptr;
}
}
