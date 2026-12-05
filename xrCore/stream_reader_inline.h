#ifndef STREAM_READER_INLINE_H
#define STREAM_READER_INLINE_H

IC CStreamReader::CStreamReader()
    : m_file_mapping_handle(NULL), m_start_offset(0), m_file_size(0), m_archive_size(0),
      m_window_size(0), m_current_offset_from_start(0), m_current_window_size(0),
      m_current_map_view_of_file(NULL), m_position(0), m_start_pointer(NULL)
{}

IC const HANDLE& CStreamReader::file_mapping_handle() const { return m_file_mapping_handle; }
IC u32 CStreamReader::elapsed() const { return m_file_size - m_position; }
IC const u32& CStreamReader::length() const { return m_file_size; }
IC u32 CStreamReader::tell() const { return m_position; }
IC void CStreamReader::seek(const u32& offset) { if (!seek_to(offset)) R_ASSERT2(false, "stream seek outside file"); }

IC void CStreamReader::close()
{
    destroy();
    CStreamReader* self = this;
    xr_delete(self);
}
#endif
