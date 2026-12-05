#include "stdafx.h"
#include "stream_reader.h"

void CStreamReader::construct(const HANDLE& mapping, const u32& base, const u32& size,
    const u32& physical_size, const u32& window)
{
    if (!construct_region(mapping, base, size, physical_size, window)) R_ASSERT2(false, "invalid stream region");
}

bool CStreamReader::construct_region(HANDLE mapping, u64 base, u32 size, u64 physical_size, u32 window)
{
    if (base > physical_size || size > physical_size - base || (size && !mapping))
        return false;
    m_file_mapping_handle = mapping;
    m_start_offset = base;
    m_file_size = size;
    m_archive_size = physical_size;
    m_window_size = _max(window, FS.dwAllocGranularity);
    m_position = 0;
    return !size || map(0);
}

void CStreamReader::destroy() { unmap(); }

void CStreamReader::unmap()
{
    if (m_current_map_view_of_file) UnmapViewOfFile(m_current_map_view_of_file);
    m_current_map_view_of_file = NULL;
    m_start_pointer = NULL;
    m_current_window_size = 0;
}

bool CStreamReader::map(u32 offset)
{
    const u64 physical = m_start_offset + offset;
    const u32 prefix = static_cast<u32>(physical % FS.dwAllocGranularity);
    const u64 aligned = physical - prefix;
    const size_t room = SIZE_MAX - prefix;
    const u32 count = static_cast<u32>(_min(size_t(_min(m_window_size, m_file_size - offset)), room));
    if (!count) return false;
    unmap();
    m_current_map_view_of_file = static_cast<u8*>(MapViewOfFile(m_file_mapping_handle, FILE_MAP_READ,
        static_cast<DWORD>(aligned >> 32), static_cast<DWORD>(aligned), size_t(prefix) + count));
    if (!m_current_map_view_of_file) return false;
    m_start_pointer = m_current_map_view_of_file + prefix;
    m_current_offset_from_start = offset;
    m_current_window_size = count;
    return true;
}

bool CStreamReader::seek_to(u32 offset)
{
    if (offset > m_file_size) return false;
    m_position = offset;
    return true;
}

void CStreamReader::advance(const int& delta)
{
    const s64 position = s64(m_position) + delta;
    if (position < 0 || position > m_file_size) { R_ASSERT2(false, "stream advance outside file"); return; }
    m_position = static_cast<u32>(position);
}

bool CStreamReader::try_read(void* buffer, u32 bytes)
{
    if (bytes > elapsed() || (bytes && !buffer)) return false;
    u8* out = static_cast<u8*>(buffer);
    while (bytes) {
        if (m_position < m_current_offset_from_start || m_position - m_current_offset_from_start >= m_current_window_size) {
            if (!map(m_position)) return false;
        }
        const u32 inside = m_position - m_current_offset_from_start;
        const u32 count = _min(bytes, m_current_window_size - inside);
        Memory.mem_copy(out, m_start_pointer + inside, count);
        out += count;
        m_position += count;
        bytes -= count;
    }
    return true;
}

void CStreamReader::r(void* buffer, u32 bytes)
{
    if (!try_read(buffer, bytes)) R_ASSERT2(false, "unable to read stream range");
}

CStreamReader* CStreamReader::open_chunk(const u32& id)
{
    BOOL compressed = FALSE;
    const u32 size = find_chunk(id, &compressed);
    if (!size || compressed) return NULL;
    CStreamReader* child = xr_new<CStreamReader>();
    if (!child->construct_region(file_mapping_handle(), m_start_offset + tell(), size, m_archive_size, m_window_size)) {
        child->close();
        return NULL;
    }
    return child;
}
