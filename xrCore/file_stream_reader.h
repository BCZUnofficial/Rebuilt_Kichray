#ifndef FILE_STREAM_READER_H
#define FILE_STREAM_READER_H

#include "stream_reader.h"

class CFileStreamReader : public CStreamReader {
private:
	typedef CStreamReader	inherited;

private:
	HANDLE					m_file_handle;

public:
	bool try_open(LPCSTR file_name, u32 window_size);
	virtual void			construct		(LPCSTR file_name, const u32 &window_size);
	virtual	void			destroy			();
};

#endif // FILE_STREAM_READER_H