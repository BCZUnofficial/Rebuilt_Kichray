#include "stdafx.h"
#pragma hdrstop

#include "rt_lzo1x.h"
#include "rt_compression_buffer.h"


//==============================================================================

#define HEAP_ALLOC(var,size) \
	lzo_align_t __LZO_MMODEL var [ ((size) + (sizeof(lzo_align_t) - 1)) / sizeof(lzo_align_t) ]

__declspec(thread) HEAP_ALLOC(rtc9_wrkmem,LZO1X_999_MEM_COMPRESS);


static bool dictionary_initialized = false;
static u8*  _LZO_Dictionary     = NULL;
static u32  _LZO_DictionarySize = 0;


//------------------------------------------------------------------------------

void
rtc9_initialize()
{
    if (dictionary_initialized)
        return;

    VERIFY(lzo_init()==LZO_E_OK);
	
	string_path     file_name;

	FS.update_path( file_name, "$game_config$","mp\\lzo-dict.bin" );

	if( FS.exist(file_name)) 
	{
		IReader*    reader = FS.r_open( file_name );
		
		R_ASSERT(reader);
		
		_LZO_DictionarySize = reader->length();
		_LZO_Dictionary     = (u8*)xr_malloc(_LZO_DictionarySize);
		
		reader->r( _LZO_Dictionary, _LZO_DictionarySize );
		FS.r_close( reader );

        Msg( "using LZO-dictionary \"%s\"", file_name );
	}
	else
	{
	    Msg( "\"%s\" not found", file_name );
	}

    dictionary_initialized = true;
}


//------------------------------------------------------------------------------

void
rtc9_uninitialize()
{
    dictionary_initialized = false;
    if( _LZO_Dictionary )
    {
        xr_free( _LZO_Dictionary );
        
        _LZO_Dictionary     = NULL;
        _LZO_DictionarySize = 0;
    }
}


//------------------------------------------------------------------------------

u32		
rtc9_csize( u32 in )
{
    return rtc_csize(in);
}


//------------------------------------------------------------------------------

u32		
rtc9_compress( void* dst, u32 dst_len, const void* src, u32 src_len )
{
    LzoCompressionBuffer output(dst, dst_len, src_len);
    if (!output.data() || !src) return 0;
    lzo_uint out_size = 0;
	int r        = LZO_E_ERROR;

    rtc9_initialize();

	if( _LZO_Dictionary )
	{
        r = lzo1x_999_compress_dict( (const lzo_byte *)src, (lzo_uint)src_len, 
                                     (lzo_byte *)output.data(), &out_size,
                                     rtc9_wrkmem, _LZO_Dictionary, _LZO_DictionarySize
                                   );
	}
	else
	{
	    r = lzo1x_999_compress( (const lzo_byte *)src, (lzo_uint)src_len, 
		                        (lzo_byte *)output.data(), &out_size,
		                        rtc9_wrkmem
		                      );
    }
    
	return output.finish(r, out_size);
}


//------------------------------------------------------------------------------

u32		
rtc9_decompress( void* dst, u32 dst_len, const void* src, u32 src_len )
{
	lzo_uint	    out_size = dst_len;
    if (!dst || !src || !src_len) return 0;
	int     r        = LZO_E_ERROR;
    
    rtc9_initialize();

    if( _LZO_Dictionary )
    {
        r = lzo1x_decompress_dict_safe( (const lzo_byte*)src, (lzo_uint)src_len, 
                                        (lzo_byte*)dst, &out_size,
                                        NULL, _LZO_Dictionary, _LZO_DictionarySize
                                      );
    }
    else
    {
	    r = lzo1x_decompress_safe( (const lzo_byte*)src, (lzo_uint)src_len,
                              (lzo_byte*)dst, &out_size,
		                      NULL
		                    );
    }

    return r == LZO_E_OK && out_size <= dst_len ? static_cast<u32>(out_size) : 0;
}

