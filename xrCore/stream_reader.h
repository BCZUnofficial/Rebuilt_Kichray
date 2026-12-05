#ifndef STREAM_READER_H
#define STREAM_READER_H

class XRCORE_API CStreamReader : public IReaderBase<CStreamReader> {
private:
	HANDLE	m_file_mapping_handle;
	u64		m_start_offset;
	u32		m_file_size;
	u64		m_archive_size;
	u32		m_window_size;

private:
	u32		m_current_offset_from_start;
	u32		m_current_window_size;
	u8		*m_current_map_view_of_file;
	u32		m_position;
	u8		*m_start_pointer;

private:
    bool map(u32 offset);
    void unmap();

private:
    CStreamReader(const CStreamReader&) = delete;
    CStreamReader& operator=(const CStreamReader&) = delete;

public:
	IC						CStreamReader		();

public:
	virtual	void			construct			(
								const HANDLE &file_mapping_handle,
								const u32 &start_offset,
								const u32 &file_size,
								const u32 &archive_size,
								const u32 &window_size
							);
	bool construct_region(HANDLE mapping, u64 base, u32 length, u64 physical_size, u32 window);
    bool try_read(void* buffer, u32 bytes);
    bool seek_to(u32 offset);
    virtual	void			destroy				();

public:
	IC		const HANDLE	&file_mapping_handle() const;
	IC		u32				elapsed				() const;
	IC		const u32		&length				() const;
	IC		void			seek				(const u32 &offset);
	IC		u32				tell				() const;
	IC		void			close				();

public:
			void			advance				(const int &offset);
			void			r					(void *buffer, u32 buffer_size);
			CStreamReader	*open_chunk			(const u32 &chunk_id);
//.			CStreamReader*open_chunk_iterator(const u32 &chunk_id, CStreamReader *previous = 0);	// 0 means first

public:
//.			void			r_string			(char *dest, u32 tgt_sz);
//.			void			r_string			(xr_string& dest);
//.			void			skip_stringZ		();
//.			void			r_stringZ			(char *dest, u32 tgt_sz);
//.			void			r_stringZ			(shared_str& dest);
//.			void			r_stringZ			(xr_string& dest);
};

#include "stream_reader_inline.h"

#endif // STREAM_READER_H