#include "stdafx.h"
#pragma hdrstop

#include "fs_internal.h"

#pragma warning(disable:4995)
#include <io.h>
#include <direct.h>
#include <fcntl.h>
#include <sys\stat.h>
#pragma warning(default:4995)

typedef void DUMMY_STUFF (const void*,const u32&,void*);
XRCORE_API DUMMY_STUFF	*g_dummy_stuff = 0;

#ifdef M_BORLAND
#	define O_SEQUENTIAL 0
#endif // M_BORLAND

#ifdef DEBUG
	XRCORE_API	u32								g_file_mapped_memory = 0;
	u32								g_file_mapped_count	= 0;
	typedef std::map<uintptr_t,std::pair<u32,shared_str> >	FILE_MAPPINGS;
	FILE_MAPPINGS					g_file_mappings;

void register_file_mapping			(void *address, const u32 &size, LPCSTR file_name)
{
	FILE_MAPPINGS::const_iterator	I = g_file_mappings.find(reinterpret_cast<uintptr_t>(address));
	VERIFY							(I == g_file_mappings.end());
	g_file_mappings.insert			(std::make_pair(reinterpret_cast<uintptr_t>(address),std::make_pair(size,shared_str(file_name))));

	g_file_mapped_memory			+= size;
	++g_file_mapped_count;
#ifdef USE_MEMORY_MONITOR
//	memory_monitor::monitor_alloc	(addres,size,"file mapping");
	string512						temp;
	sprintf_s						(temp, sizeof(temp),"file mapping: %s",file_name);
	memory_monitor::monitor_alloc	(address,size,temp);
#endif // USE_MEMORY_MONITOR
}

void unregister_file_mapping		(void *address, const u32 &size)
{
	FILE_MAPPINGS::iterator			I = g_file_mappings.find(reinterpret_cast<uintptr_t>(address));
	VERIFY							(I != g_file_mappings.end());
//	VERIFY2							((*I).second.first == size,make_string("file mapping sizes are different: %d -> %d",(*I).second.first,size));
	g_file_mapped_memory			-= (*I).second.first;
	--g_file_mapped_count;

	g_file_mappings.erase			(I);

#ifdef USE_MEMORY_MONITOR
	memory_monitor::monitor_free	(address);
#endif // USE_MEMORY_MONITOR
}

XRCORE_API void dump_file_mappings	()
{
	Msg								("* active file mappings (%d):",g_file_mappings.size());

	FILE_MAPPINGS::const_iterator	I = g_file_mappings.begin();
	FILE_MAPPINGS::const_iterator	E = g_file_mappings.end();
	for ( ; I != E; ++I)
		Msg							(
			"* [%p][%d][%s]",
			reinterpret_cast<void*>((*I).first),
			(*I).second.first,
			(*I).second.second.c_str()
		);
}
#endif // DEBUG
//////////////////////////////////////////////////////////////////////
// Tools
//////////////////////////////////////////////////////////////////////
//---------------------------------------------------
void VerifyPath(LPCSTR path)
{
	string1024 tmp;
	for(int i=0;path[i];i++){
		if( path[i]!='\\' || i==0 )
			continue;
		CopyMemory( tmp, path, i );
		tmp[i] = 0;
        _mkdir(tmp);
	}
}
void*  FileDownload(LPCSTR fn, u32* pdwSize)
{
	int		hFile;
	u32		size;
	void*	buf;

#ifdef _EDITOR
	hFile	= _open(fn,O_RDONLY|O_BINARY|O_SEQUENTIAL);
#else
	hFile	= _open(fn,O_RDONLY|O_BINARY|O_SEQUENTIAL,_S_IREAD);
#endif
	if (hFile<0)	{
		Sleep	(1);
#ifdef _EDITOR
		hFile	= _open(fn,O_RDONLY|O_BINARY|O_SEQUENTIAL);
#else
		hFile	= _open(fn,O_RDONLY|O_BINARY|O_SEQUENTIAL,_S_IREAD);
#endif
	}
    if (pdwSize) *pdwSize = 0;
    if (hFile < 0) return NULL;
    const __int64 physical = _filelengthi64(hFile);
    if (physical < 0 || physical > INT_MAX) {
        Msg("! Cannot represent file length: %s", fn);
        _close(hFile);
        return NULL;
    }
    size = static_cast<u32>(physical);
    buf = Memory.mem_alloc(size ? size : 1
#ifdef DEBUG_MEMORY_NAME
		,"FILE in memory"
#endif // DEBUG_MEMORY_NAME
		);
	const int read = buf ? _read(hFile,buf,size) : -1;
    _close(hFile);
    if (read != static_cast<int>(size)) { xr_free(buf); return NULL; }
	if (pdwSize) *pdwSize = size;
	return buf;
}

typedef char MARK[9];
IC void mk_mark(MARK& M, const char* S)
{	strncpy(M,S,8); }

void  FileCompress	(const char *fn, const char* sign, void* data, u32 size)
{
	MARK M; mk_mark(M,sign);

	int H	= open(fn,O_BINARY|O_CREAT|O_WRONLY|O_TRUNC,S_IREAD|S_IWRITE);
	R_ASSERT2(H>0,fn);
	_write	(H,&M,8);
	_writeLZ(H,data,size);
	_close	(H);
}

void*  FileDecompress	(const char *fn, const char* sign, u32* size)
{
    if (size) *size = 0;
    MARK expected, signature;
    mk_mark(expected, sign);
    const int file = _open(fn, O_BINARY | O_RDONLY);
    if (file < 0) return NULL;
    const __int64 length = _filelengthi64(file);
    void* data = NULL;
    unsigned plain_size = 0;
    if (length >= 12 && length - 8 <= INT_MAX && _read(file, signature, 8) == 8 &&
        memcmp(expected, signature, 8) == 0)
        plain_size = _readLZ(file, data, static_cast<u32>(length - 8));
    _close(file);
    if (size) *size = plain_size;
    return data;
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////
//---------------------------------------------------
// memory
CMemoryWriter::~CMemoryWriter() 
{	xr_free(data);	}

void CMemoryWriter::w	(const void* ptr, u32 count)
{
	if (position+count > mem_size) {
		// reallocate
		if (mem_size==0)	mem_size=128;
		while (mem_size <= (position+count)) mem_size*=2;
		if (0==data)		data = (BYTE*)	Memory.mem_alloc	(mem_size
#ifdef DEBUG_MEMORY_NAME
			,		"CMemoryWriter - storage"
#endif // DEBUG_MEMORY_NAME
			);
		else				data = (BYTE*)	Memory.mem_realloc	(data,mem_size
#ifdef DEBUG_MEMORY_NAME
			,	"CMemoryWriter - storage"
#endif // DEBUG_MEMORY_NAME
			);
	}
	CopyMemory	(data+position,ptr,count);
	position		+=count;
	if (position>file_size) file_size=position;
}

//static const u32 mb_sz = 0x1000000;
bool CMemoryWriter::save_to	(LPCSTR fn)
{
	IWriter* F 		= FS.w_open(fn);
    if (F){
	    F->w		(pointer(),size());
    	FS.w_close	(F);
        return 		true;
    }
    return false;
}


void	IWriter::open_chunk	(u32 type)
{
	w_u32(type);
	chunk_pos.push(tell());
	w_u32(0);	// the place for 'size'
}
void	IWriter::close_chunk	()
{
	VERIFY(!chunk_pos.empty());

	int pos			= tell();
	seek			(chunk_pos.top());
	w_u32			(pos-chunk_pos.top()-4);
	seek			(pos);
	chunk_pos.pop	();
}
u32	IWriter::chunk_size	()					// returns size of currently opened chunk, 0 otherwise
{
	if (chunk_pos.empty())	return 0;
	return tell() - chunk_pos.top()-4;
}

void	IWriter::w_compressed(void* ptr, u32 count)
{
	BYTE*		dest	= 0;
	unsigned	dest_sz	= 0;
	_compressLZ	(&dest,&dest_sz,ptr,count);
	
	if (g_dummy_stuff)
		g_dummy_stuff	(dest,dest_sz,dest);

	if (dest && dest_sz)
		w(dest,dest_sz);
	xr_free		(dest);
}

void	IWriter::w_chunk(u32 type, void* data, u32 size)
{
	open_chunk	(type);
	if (type & CFS_CompressMark)	w_compressed(data,size);
	else							w			(data,size);
	close_chunk	();
}
void 	IWriter::w_sdir	(const Fvector& D) 
{
	Fvector C;
	float mag		= D.magnitude();
	if (mag>EPS_S)	{
		C.div		(D,mag);
	} else {
		C.set		(0,0,1);
		mag			= 0;
	}
	w_dir	(C);
	w_float (mag);
}
void	IWriter::w_printf(const char* format, ...)
{
	va_list mark;
	char buf[1024];
	va_start( mark, format );
	vsprintf( buf, format, mark );
	w		( buf, xr_strlen(buf) );
}

//---------------------------------------------------
// base stream
IReader*	IReader::open_chunk(u32 ID)
{
	BOOL	bCompressed;
	u32	dwSize = find_chunk(ID,&bCompressed);
	if (dwSize!=0) {
		if (bCompressed) {
			BYTE*		dest;
			unsigned	dest_sz;
			_decompressLZ(&dest,&dest_sz,pointer(),dwSize);
            if (!dest) return NULL;
			return xr_new<CTempReader>	(dest,		dest_sz,		tell()+dwSize);
		} else {
			return xr_new<IReader>		(pointer(),	dwSize,			tell()+dwSize);
		}
	} else return 0;
};
void	IReader::close()
{	xr_delete((IReader*)this); }

IReader*	IReader::open_chunk_iterator	(u32& ID, IReader* _prev)
{
	if (0==_prev)	{
		// first
		rewind		();
	} else {
		// next
		seek		(_prev->iterpos);
		_prev->close();
	}

	//	open
	if			(elapsed()<8)	return		NULL;
	ID			= r_u32	()		;
	u32 _size	= r_u32	()		;
    if (_size > static_cast<u32>(elapsed())) return NULL;
	if ( ID & CFS_CompressMark )
	{
		// compressed
		u8*				dest	;
		unsigned		dest_sz	;
		_decompressLZ	(&dest,&dest_sz,pointer(),_size);
        if (!dest) return NULL;
		return xr_new<CTempReader>	(dest,		dest_sz,	tell()+_size);
	} else {
		// normal
		return xr_new<IReader>		(pointer(),	_size,		tell()+_size);
	}
}

void	IReader::r	(void *p,int cnt)
{
	VERIFY				(Pos+cnt<=Size);
	CopyMemory		(p,pointer(),cnt);
	advance				(cnt);
#ifdef DEBUG
	BOOL	bShow		= FALSE		;
	if (dynamic_cast<CFileReader*>(this))			bShow = TRUE;
	if (dynamic_cast<CVirtualFileReader*>(this))	bShow = TRUE;
	if (bShow)			{
  		FS.dwOpenCounter	++		;
	}
#endif
};

IC BOOL			is_term		(char a) { return (a==13)||(a==10); };
IC u32	IReader::advance_term_string()
{
	u32 sz		= 0;
	char *src 	= (char *) data;
	while (!eof()) {
        Pos++;
        sz++;
		if (!eof()&&is_term(src[Pos])) {
        	while(!eof()&&is_term(src[Pos])) Pos++;
			break;
		}
	}
    return sz;
}
void	IReader::r_string	(char *dest, u32 tgt_sz)
{
	char *src 	= (char *) data+Pos;
	u32 sz 		= advance_term_string();
    R_ASSERT2(sz<(tgt_sz-1),"Dest string less than needed.");
    strncpy		(dest,src,sz);
    dest[sz]	= 0;
}
void	IReader::r_string	(xr_string& dest)
{
	char *src 	= (char *) data+Pos;
	u32 sz 		= advance_term_string();
    dest.assign	(src,sz);
}
void	IReader::r_stringZ	(char *dest, u32 tgt_sz)
{
	char *src 	= (char *) data;
	u32 sz 		= xr_strlen(src);
    R_ASSERT2(sz<tgt_sz,"Dest string less than needed.");
	while ((src[Pos]!=0) && (!eof())) *dest++ = src[Pos++];
	*dest		=	0;
	Pos++;
}
void 	IReader::r_stringZ	(shared_str& dest)
{
	dest		= (char*)(data+Pos);
    Pos			+=(dest.size()+1);
}
void	IReader::r_stringZ	(xr_string& dest)
{
    dest 		= (char*)(data+Pos);
    Pos			+=int(dest.size()+1);
};

void	IReader::skip_stringZ	()
{
	char *src = (char *) data;
	while ((src[Pos]!=0) && (!eof())) Pos++;
	Pos		++;
};

//---------------------------------------------------
// temp stream
CTempReader::~CTempReader()
{	xr_free(data);	};
//---------------------------------------------------
// pack stream
CPackReader::~CPackReader()
{
#ifdef DEBUG
	unregister_file_mapping	(base_address,Size);
#endif // DEBUG

	UnmapViewOfFile	(base_address);
};
//---------------------------------------------------
// file stream
CFileReader::CFileReader(const char *name)
{
    u32 bytes = 0;
    data = static_cast<char*>(FileDownload(name, &bytes));
    Size = data ? static_cast<int>(bytes) : -1;
    Pos		= 0;
};
CFileReader::~CFileReader()
{	xr_free(data);	};
//---------------------------------------------------
// compressed stream
CCompressedReader::CCompressedReader(const char *name, const char *sign)
{
    data	= (char *)FileDecompress(name,sign,(u32*)&Size);
    Pos		= 0;
}
CCompressedReader::~CCompressedReader()
{	xr_free(data);	};


CVirtualFileRW::CVirtualFileRW(const char *cFileName) 
{
	// Open the file
	hSrcFile		= CreateFile(cFileName, GENERIC_READ|GENERIC_WRITE, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
	R_ASSERT3		(hSrcFile!=INVALID_HANDLE_VALUE,cFileName,Debug.error2string(GetLastError()));
	Size			= (int)GetFileSize(hSrcFile, NULL);
	R_ASSERT3		(Size,cFileName,Debug.error2string(GetLastError()));

	hSrcMap			= CreateFileMapping (hSrcFile, 0, PAGE_READWRITE, 0, 0, 0);
	R_ASSERT3		(hSrcMap!=INVALID_HANDLE_VALUE,cFileName,Debug.error2string(GetLastError()));

	data			= (char*)MapViewOfFile (hSrcMap, FILE_MAP_ALL_ACCESS, 0, 0, 0);
	R_ASSERT3		(data,cFileName,Debug.error2string(GetLastError()));

#ifdef DEBUG
	register_file_mapping	(data,Size,cFileName);
#endif // DEBUG
}

CVirtualFileRW::~CVirtualFileRW() 
{
#ifdef DEBUG
	unregister_file_mapping	(data,Size);
#endif // DEBUG

	UnmapViewOfFile ((void*)data);
	CloseHandle		(hSrcMap);
	CloseHandle		(hSrcFile);
}

CVirtualFileReader::CVirtualFileReader(const char* name)
{
    data = NULL;
    Size = -1;
    hSrcMap = NULL;
    hSrcFile = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ|FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER size;
    if (hSrcFile == INVALID_HANDLE_VALUE || !GetFileSizeEx(hSrcFile, &size) || size.QuadPart <= 0 ||
        size.QuadPart > INT_MAX) return;
    hSrcMap = CreateFileMapping(hSrcFile, NULL, PAGE_READONLY, 0, 0, NULL);
    if (!hSrcMap) return;
    data = static_cast<char*>(MapViewOfFile(hSrcMap, FILE_MAP_READ, 0, 0, static_cast<size_t>(size.QuadPart)));
    if (!data) return;
    Size = static_cast<int>(size.QuadPart);
#ifdef DEBUG
    register_file_mapping(data, Size, name);
#endif
}

CVirtualFileReader::~CVirtualFileReader()
{
    if (data) {
#ifdef DEBUG
        unregister_file_mapping(data, Size);
#endif
        UnmapViewOfFile(data);
    }
    if (hSrcMap) CloseHandle(hSrcMap);
    if (hSrcFile != INVALID_HANDLE_VALUE) CloseHandle(hSrcFile);
}

