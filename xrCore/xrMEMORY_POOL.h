#ifndef xrMemory_POOLh
#define xrMemory_POOLh
#pragma once

class xrMemory;

#if defined(KR_STATIC_SERVICES) && !defined(XRCORE_EXPORTS)
class MEMPOOL;
#else
#ifdef KR_STATIC_SERVICES
#include "xrCore_platform.h"
#endif

class	MEMPOOL
{
#ifdef DEBUG_MEMORY_MANAGER
	friend class xrMemory;
#endif // DEBUG_MEMORY_MANAGER
private:
#ifdef KR_STATIC_SERVICES
	// A CRT destructor can return a block after any initializer segment.
	// The zero-initialized lock has exactly the lifetime of the pool storage.
	struct {
		SRWLOCK native;
		void Enter() { AcquireSRWLockExclusive(&native); }
		void Leave() { ReleaseSRWLockExclusive(&native); }
	} cs;
#else
	xrCriticalSection	cs;
#endif
	u32					s_sector;		// large-memory sector size
	u32					s_element;		// element size, for example 32
	u32					s_count;		// element count = [s_sector/s_element]
	u32					s_offset;		// header size
	u32					block_count;	// block count
	u8*					list;
	u8*					sectors;
	size_t				live_elements;
	bool				release_when_empty;
private:
	// Each element starts one byte before a 16-byte boundary.
	static ICF u8* next(const u8* slot)
	{
		u8* link;
		memcpy(&link, slot, sizeof(link));
		return link;
	}
	static ICF void set_next(u8* slot, u8* link)
	{
		memcpy(slot, &link, sizeof(link));
	}
	void				block_create	();
	void				release_sectors();
public:
	void				_initialize		(u32 _element, u32 _sector, u32 _header);
	void				release_unused();

#if defined(PROFILE_CRITICAL_SECTIONS) && !defined(KR_STATIC_SERVICES)
	ICF					MEMPOOL			(): cs(MUTEX_PROFILE_ID(memory_pool)){}
#endif // PROFILE_CRITICAL_SECTIONS
	
	ICF u32				get_block_count	()	{ return block_count; }
	ICF u32				get_element		()	{ return s_element; }

	ICF void*			create			()
	{
		cs.Enter		();
		if (0==list)	block_create();

		u8* E = list;
		if (E) {
			list = next(E);
			++live_elements;
		}
		cs.Leave		();
		return			E;
	}
	ICF void			destroy			(void* &P)
	{
		cs.Enter		();
		set_next((u8*)P, list);
		list			= (u8*)P;
		if (!--live_elements && release_when_empty)
			release_sectors();
		cs.Leave		();
	}
};
#endif
#endif
