#include "xrCore/xrCore.h"
#include "saved_game_data.h"
#include "alife_space.h"
#include "../xrLevel.h"
#include "xrMessages.h"
#include "../../xrNetServer/net_utils.h"
#include <climits>
#include <memory>

namespace {
template<typename T> T read_field(const u8* address)
{
    T value;
    memcpy(&value, address, sizeof(T));
    return value;
}

bool valid_objects(const u8* data, u32 size)
{
    if (size < sizeof(u32)) return false;
    const u32 count = read_field<u32>(data);
    if (!count) return false;
    const u8* p = data + sizeof(u32);
    const u8* end = data + size;
    for (u32 i = 0; i != count; ++i) {
        for (u16 message : {u16(M_SPAWN), u16(M_UPDATE)}) {
            if (end - p < sizeof(u16)) return false;
            const u16 bytes = read_field<u16>(p);
            p += sizeof(u16);
            if (bytes < sizeof(u16) || bytes > NET_PacketSizeLimit ||
                bytes > end - p || read_field<u16>(p) != message)
                return false;
            if (message == M_SPAWN) {
                const u8* name = p + sizeof(u16);
                const void* nul = memchr(name, 0, bytes - sizeof(u16));
                if (!nul || nul == name || static_cast<const u8*>(nul) - name >= sizeof(string64))
                    return false;
            }
            p += bytes;
        }
    }
    return p == end;
}

bool next_chunk(const u8*& p, const u8* end, u32& id, const u8*& body, u32& bytes)
{
    if (end - p < 2 * sizeof(u32)) return false;
    id = read_field<u32>(p);
    bytes = read_field<u32>(p + sizeof(u32));
    body = p + 2 * sizeof(u32);
    if (bytes > end - body) return false;
    p = body + bytes;
    return true;
}

bool valid_spawn(const u8* p, u32 size)
{
    const u8* end = p + size;
    bool found_header = false;
    while (p != end) {
        u32 id, bytes;
        const u8* body;
        if (!next_chunk(p, end, id, body, bytes)) return false;
        if (id == 0) {
            if (found_header || bytes < 1 + sizeof(xrGUID)) return false;
            const void* nul = memchr(body, 0, bytes - sizeof(xrGUID));
            if (!nul || nul == body) return false;
            found_header = true;
        }
    }
    return found_header;
}

bool valid_chunks(const u8* p, u32 size)
{
    const u8* end = p + size;
    const u32 required = (1u << ALIFE_CHUNK_DATA) | (1u << SPAWN_CHUNK_DATA) |
        (1u << OBJECT_CHUNK_DATA) | (1u << GAME_TIME_CHUNK_DATA) | (1u << REGISTRY_CHUNK_DATA);
    u32 seen = 0;
    while (p != end) {
        u32 id, bytes;
        const u8* body;
        if (!next_chunk(p, end, id, body, bytes)) return false;
        // The simulator reads the five required chunks directly, without
        // individual decompression. Other top-level chunks are optional.
        const u32 base_id = id & ~CFS_CompressMark;
        if (base_id >= 32 || !(required & (1u << base_id))) continue;
        if (id != base_id || (seen & (1u << id))) return false;
        seen |= 1u << id;
        switch (id) {
        case ALIFE_CHUNK_DATA:
            if (bytes < sizeof(u32) || read_field<u32>(body) < 2) return false;
            break;
        case SPAWN_CHUNK_DATA:
            if (!valid_spawn(body, bytes)) return false;
            break;
        case OBJECT_CHUNK_DATA:
            if (!valid_objects(body, bytes)) return false;
            break;
        case GAME_TIME_CHUNK_DATA:
            if (bytes < sizeof(ALife::_TIME_ID) + 2 * sizeof(float)) return false;
            break;
        case REGISTRY_CHUNK_DATA:
            if (!bytes) return false;
            break;
        }
    }
    return seen == required;
}
}

const char* SavedGameData::decode(IReader& file)
{
    xr_free(data);
    size = 0;
    constexpr u32 header = 3 * sizeof(u32);
    if (file.elapsed() <= int(header)) return "incomplete header or missing LZO stream";
    const u8* input = static_cast<const u8*>(file.pointer());
    if (read_field<u32>(input) != u32(-1) || read_field<u32>(input + 4) < 2)
        return "invalid save signature or version";
    const u32 declared = read_field<u32>(input + 8);
    const u32 compressed = file.elapsed() - header;
    // IReader uses signed offsets. Even LZO1X's extended match lengths add
    // at most 255 output bytes per length byte.
    if (!declared || declared > INT_MAX || u64(declared) > u64(compressed) * 256)
        return "unrepresentable or inconsistent unpacked size";
    u8* decoded = static_cast<u8*>(xr_malloc(declared));
    if (!decoded) return "could not allocate the unpacked save";
    const u32 actual = rtc_decompress(decoded, declared, input + header, compressed);
    if (actual != declared || !valid_chunks(decoded, declared)) {
        xr_free(decoded);
        return actual == declared ? "invalid save chunk or packet framing" : "incorrect LZO stream or unpacked size";
    }
    data = decoded;
    size = declared;
    return nullptr;
}

const char* SavedGameData::write(LPCSTR path, const void* input, u32 bytes, u32& written)
{
    written = 0;
    const u32 header[] = { u32(-1), ALIFE_VERSION, bytes };
    const u32 capacity = rtc_csize(bytes);
    if (!input || !bytes || bytes > INT_MAX || !capacity || capacity > u32(-1) - sizeof(header))
        return "unrepresentable save size";
    std::unique_ptr<u8[]> record(new u8[sizeof(header) + capacity]);
    memcpy(record.get(), header, sizeof(header));
    const u32 size = rtc_compress(record.get() + sizeof(header), capacity, input, bytes);
    if (!size || size > capacity) return "LZO compression failed";
    if (size > INT_MAX - sizeof(header)) return "stored save exceeds IReader range";
    if (!FS.write_file_atomic(path, record.get(), sizeof(header) + size)) return "could not publish save";
    written = sizeof(header) + size;
    return nullptr;
}
