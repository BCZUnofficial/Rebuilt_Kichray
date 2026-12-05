#include "stdafx.h"
#pragma hdrstop


// #include "rt_lzo.h"
#include "rt_lzo1x.h"
#include "rt_compression_buffer.h"


#define HEAP_ALLOC(var,size) \
	lzo_align_t __LZO_MMODEL var [ ((size) + (sizeof(lzo_align_t) - 1)) / sizeof(lzo_align_t) ]

__declspec(thread) HEAP_ALLOC(rtc_wrkmem,LZO1X_1_MEM_COMPRESS);


void	rtc_initialize	()
{
	VERIFY			(lzo_init()==LZO_E_OK);
}

u32		rtc_csize		(u32 in)
{
	const u64 bound = u64(in) + in / 16 + 64 + 3;
	return bound <= u32(-1) ? static_cast<u32>(bound) : 0;
}

u32		rtc_compress	(void *dst, u32 dst_len, const void* src, u32 src_len)
{
	LzoCompressionBuffer output(dst, dst_len, src_len);
	if (!output.data() || !src) return 0;
	lzo_uint		out_size	= 0;
	int r = lzo1x_1_compress	( 
		(const lzo_byte *) src, (lzo_uint)	src_len, 
		(lzo_byte *) output.data(), &out_size,
		rtc_wrkmem);
	return output.finish(r, out_size);
}
u32		rtc_decompress	(void *dst, u32 dst_len, const void* src, u32 src_len)
{
	lzo_uint		out_size	= dst_len;
	if (!dst || !src || !src_len) return 0;
	int r = lzo1x_decompress_safe	( 
		(const lzo_byte *) src, (lzo_uint)	src_len,
		(lzo_byte *) dst,		&out_size,
		rtc_wrkmem);
	return r == LZO_E_OK && out_size <= dst_len ? static_cast<u32>(out_size) : 0;
}


