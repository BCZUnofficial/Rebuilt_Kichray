#include "stdafx.h"
#pragma hdrstop

#include "xrMemory_align.h"
#include "xrMemory_layout.h"
#include "xrMemory_pure.h"

#ifndef	__BORLANDC__

#ifndef DEBUG_MEMORY_MANAGER
#	define	debug_mode 0
#endif // DEBUG_MEMORY_MANAGER

#ifdef DEBUG_MEMORY_MANAGER
	XRCORE_API void*	g_globalCheckAddr = NULL;
#endif // DEBUG_MEMORY_MANAGER

#ifdef DEBUG_MEMORY_MANAGER
	extern void save_stack_trace	();
#endif // DEBUG_MEMORY_MANAGER

#ifdef KR_STATIC_SERVICES
#include <type_traits>
static_assert(std::is_trivial<MEMPOOL>::value, "Static memory pools must outlive CRT cleanup");
#endif
MEMPOOL		mem_pools			[mem_pools_count];

// MSVC
ICF	u8*		acc_header			(void* P)	{	u8*		_P		= (u8*)P;	return	_P-1;	}
ICF	u32		get_header			(void* P)	{	return	(u32)*acc_header(P);				}
ICF	u32		get_pool			(size_t size)
{
	return xr_memory_layout::pool(size);
}

#ifdef PURE_ALLOC
bool	g_use_pure_alloc		= false;
#endif // PURE_ALLOC

void*	xrMemory::mem_alloc		(size_t size
#	ifdef DEBUG_MEMORY_NAME
								 , const char* _name
#	endif // DEBUG_MEMORY_NAME
								 )
{
	stat_calls++;

#ifdef PURE_ALLOC
	static bool g_use_pure_alloc_initialized = false;
	if (!g_use_pure_alloc_initialized) {
		g_use_pure_alloc_initialized	= true;
		g_use_pure_alloc				= 
#	ifdef XRCORE_STATIC
			true
#	else // XRCORE_STATIC
			!!strstr(GetCommandLine(),"-pure_alloc")
#	endif // XRCORE_STATIC
			;
	}

	if (g_use_pure_alloc) {
		void							*result = malloc(size);
#ifdef USE_MEMORY_MONITOR
		memory_monitor::monitor_alloc	(result,size,_name);
#endif // USE_MEMORY_MONITOR
		return							(result);
	}
#endif // PURE_ALLOC

	size_t total;
	if (!xr_memory_layout::block_size(size, debug_mode ? 4 : 0, total))
		return NULL;

#ifdef DEBUG_MEMORY_MANAGER
	if (mem_initialized) debug_cs.Enter();
	if (mem_initialized) save_stack_trace();
#endif
	const u32 pool = mem_initialized ? get_pool(total) : mem_generic;
	u8* block = static_cast<u8*>(pool == mem_generic ?
		xr_aligned_offset_malloc(total, 16, 1) : mem_pools[pool].create());
	if (!block) {
#ifdef DEBUG_MEMORY_MANAGER
		if (mem_initialized) debug_cs.Leave();
#endif
		return NULL;
	}
	*block = static_cast<u8>(pool);
	void* _ptr = block + 1;

#ifdef DEBUG_MEMORY_MANAGER
	if		(debug_mode)		dbg_register		(_ptr,size,_name);
	if (mem_initialized)		debug_cs.Leave		();
	//if(g_globalCheckAddr==_ptr){
	//	__debugbreak();
	//}
	//if (_name && (0==strcmp(_name,"class ISpatial *")) && (size==376))
	//{
	//	__debugbreak();
	//}
#endif // DEBUG_MEMORY_MANAGER
#ifdef USE_MEMORY_MONITOR
	memory_monitor::monitor_alloc	(_ptr,size,_name);
#endif // USE_MEMORY_MONITOR
	return	_ptr;
}

void	xrMemory::mem_free		(void* P)
{
	if (!P) return;
	stat_calls++;
#ifdef USE_MEMORY_MONITOR
	memory_monitor::monitor_free(P);
#endif // USE_MEMORY_MONITOR

#ifdef PURE_ALLOC
	if (g_use_pure_alloc) {
		free					(P);
		return;
	}
#endif // PURE_ALLOC

#ifdef DEBUG_MEMORY_MANAGER
	if(g_globalCheckAddr==P)
		__debugbreak();
#endif // DEBUG_MEMORY_MANAGER

#ifdef DEBUG_MEMORY_MANAGER
	if (mem_initialized)		debug_cs.Enter		();
#endif // DEBUG_MEMORY_MANAGER
	if		(debug_mode)		dbg_unregister	(P);
	u32	pool					= get_header	(P);
	void* _real					= (void*)(((u8*)P)-1);
	if (mem_generic==pool)		
	{
		// generic
		xr_aligned_free			(_real);
	} else {
		// pooled
		VERIFY2					(pool<mem_pools_count,"Memory corruption");
		mem_pools[pool].destroy	(_real);
	}
#ifdef DEBUG_MEMORY_MANAGER
	if (mem_initialized)		debug_cs.Leave	();
#endif // DEBUG_MEMORY_MANAGER
}

extern BOOL	g_bDbgFillMemory	;

void*	xrMemory::mem_realloc	(void* P, size_t size
#ifdef DEBUG_MEMORY_NAME
								 , const char* _name
#endif // DEBUG_MEMORY_NAME
								 )
{
	stat_calls++;
#ifdef PURE_ALLOC
	if (g_use_pure_alloc) {
		void							*result = realloc(P,size);
#	ifdef USE_MEMORY_MONITOR
		memory_monitor::monitor_free	(P);
		memory_monitor::monitor_alloc	(result,size,_name);
#	endif // USE_MEMORY_MONITOR
		return							(result);
	}
#endif // PURE_ALLOC
	if (0==P) {
		return mem_alloc	(size
#	ifdef DEBUG_MEMORY_NAME
		,_name
#	endif // DEBUG_MEMORY_NAME
		);
	}

	const size_t footer = debug_mode ? 4 : 0;
	size_t total;
	if (!xr_memory_layout::block_size(size, footer, total))
		return NULL;

#ifdef DEBUG_MEMORY_MANAGER
	if (g_globalCheckAddr == P) __debugbreak();
	if (mem_initialized) debug_cs.Enter();
#endif
	const u32 current = get_header(P);
	const u32 destination = mem_initialized ? get_pool(total) : mem_generic;
	u8* block = acc_header(P);
	void* result = NULL;
	if (current == mem_generic && destination == mem_generic) {
#ifdef DEBUG_MEMORY_MANAGER
		// With tracking enabled, keep the old record until a replacement succeeds.
		if (!debug_mode)
#endif
		{
			u8* replacement = static_cast<u8*>(xr_aligned_offset_realloc(
				block, total == 1 ? 2 : total, 16, 1));
			if (replacement) {
				*replacement = mem_generic;
				result = replacement + 1;
#ifdef USE_MEMORY_MONITOR
				memory_monitor::monitor_free(P);
				memory_monitor::monitor_alloc(result, size, _name);
#endif
			}
#ifdef DEBUG_MEMORY_MANAGER
			if (mem_initialized) debug_cs.Leave();
#endif
			return result;
		}
	}
	R_ASSERT2(current == mem_generic || current < mem_pools_count, "Memory corruption");
	const size_t capacity = current == mem_generic ? xr_aligned_msize(block) : mem_pools[current].get_element();
	result = mem_alloc(size
#ifdef DEBUG_MEMORY_NAME
		, _name
#endif
	);
	if (result) {
		const size_t available = capacity - 1 - footer;
		memcpy(result, P, size < available ? size : available);
		mem_free(P);
	}
#ifdef DEBUG_MEMORY_MANAGER
	if (mem_initialized) debug_cs.Leave();
	if (g_globalCheckAddr == result) __debugbreak();
#endif
	return result;
}

#endif // __BORLANDC__
