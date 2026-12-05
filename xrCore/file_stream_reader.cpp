#include "stdafx.h"
#include "file_stream_reader.h"

bool CFileStreamReader::try_open(LPCSTR path, u32 window)
{
    m_file_handle = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (m_file_handle == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(m_file_handle, &size) || size.QuadPart < 0 || u64(size.QuadPart) > UINT32_MAX)
        return false;
    HANDLE mapping = NULL;
    if (size.QuadPart) {
        mapping = CreateFileMapping(m_file_handle, NULL, PAGE_READONLY, 0, 0, NULL);
        if (!mapping) return false;
    }
    return construct_region(mapping, 0, size.LowPart, size.QuadPart, window);
}

void CFileStreamReader::construct(LPCSTR path, const u32& window)
{
    if (!try_open(path, window)) R_ASSERT2(false, path);
}

void CFileStreamReader::destroy()
{
    inherited::destroy();
    if (file_mapping_handle()) CloseHandle(file_mapping_handle());
    if (m_file_handle != INVALID_HANDLE_VALUE) CloseHandle(m_file_handle);
}
