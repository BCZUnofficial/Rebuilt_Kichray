#include "stdafx.h"
#pragma hdrstop

#include "xrMemory_POOL.h"
#include "xrMemory_align.h"

void	MEMPOOL::block_create	()
{
	// Allocate
	R_ASSERT				(0==list);
	list = (u8*)xr_aligned_offset_malloc(s_sector + sizeof(sectors), 16, s_offset);
	if (!list) return;
	set_next(list + s_sector, sectors);
	sectors = list;

	// Partition
	for (u32 it=0; it<(s_count-1); it++)
	{
		u8*	E				= list + it*s_element;
		set_next(E, E+s_element);
	}
	set_next(list+(s_count-1)*s_element, NULL);
	block_count				++;
}

void	MEMPOOL::_initialize	(u32 _element, u32 _sector, u32 _header)
{
	R_ASSERT		(_element < _sector/2);
	// Some process-lifetime objects outlive Core._destroy(). Keep their pool
	// and free list valid across a subsequent Core._initialize().
	cs.Enter();
	release_when_empty = false;
	if (s_element) {
		cs.Leave();
		return;
	}
	s_sector		= _sector;
	s_element		= _element;
	s_count			= s_sector/s_element;
	s_offset		= _header;
	list			= NULL;
	block_count		= 0;
	cs.Leave();
}

void MEMPOOL::release_sectors()
{
	while (sectors) {
		u8* sector = sectors;
		sectors = next(sector + s_sector);
		xr_aligned_free(sector);
	}
	list = NULL;
	block_count = 0;
}

void MEMPOOL::release_unused()
{
	cs.Enter();
	release_when_empty = true;
	if (!live_elements)
		release_sectors();
	cs.Leave();
}
