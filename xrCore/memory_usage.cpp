#include "stdafx.h"
#include <malloc.h>
#include <errno.h>

XRCORE_API void vminfo (size_t *_free, size_t *reserved, size_t *committed) {
	MEMORY_BASIC_INFORMATION memory_info;
	memory_info.BaseAddress = 0;
	*_free = *reserved = *committed = 0;
	while (VirtualQuery (memory_info.BaseAddress, &memory_info, sizeof (memory_info))) {
		switch (memory_info.State) {
		case MEM_FREE:
			*_free		+= memory_info.RegionSize;
			break;
		case MEM_RESERVE:
			*reserved	+= memory_info.RegionSize;
			break;
		case MEM_COMMIT:
			*committed += memory_info.RegionSize;
			break;
		}
		memory_info.BaseAddress = (char *) memory_info.BaseAddress + memory_info.RegionSize;
	}
}

XRCORE_API void log_vminfo	()
{
	size_t  w_free, w_reserved, w_committed;
	vminfo	(&w_free, &w_reserved, &w_committed);
	Msg		(
		"* [win32]: free[%zu K], reserved[%zu K], committed[%zu K]",
		w_free/1024,
		w_reserved/1024,
		w_committed/1024
	);
}

size_t mem_usage_impl(HANDLE heap, size_t* pBlocksUsed, size_t* pBlocksFree)
{
	if (pBlocksUsed) *pBlocksUsed = 0;
	if (pBlocksFree) *pBlocksFree = 0;
	if (!HeapLock(heap)) {
		FATAL("Cannot lock heap for memory statistics");
		return 0;
	}

	size_t total = 0, used = 0, free_blocks = 0;
	PROCESS_HEAP_ENTRY entry = {};
	while (HeapWalk(heap, &entry)) {
		if (entry.wFlags & (PROCESS_HEAP_REGION | PROCESS_HEAP_UNCOMMITTED_RANGE))
			continue;
		if (entry.wFlags & PROCESS_HEAP_ENTRY_BUSY) {
#ifdef _WIN64
			// cbData is a DWORD even in the 64-bit Windows SDK.
			const size_t bytes = HeapSize(heap, HEAP_NO_SERIALIZE, entry.lpData);
			if (bytes == size_t(-1)) {
				HeapUnlock(heap);
				FATAL("Cannot obtain heap block size");
				return 0;
			}
			total += bytes;
#else
			total += entry.cbData;
#endif
			++used;
		} else {
			++free_blocks;
		}
	}
	const DWORD status = GetLastError();
	HeapUnlock(heap);
	if (status != ERROR_NO_MORE_ITEMS && status != ERROR_CALL_NOT_IMPLEMENTED) {
		FATAL("Cannot enumerate heap for memory statistics");
		return 0;
	}
	// Historical callers divide these two counters by 1024.
	if (pBlocksUsed) *pBlocksUsed = 1024 * used;
	if (pBlocksFree) *pBlocksFree = 1024 * free_blocks;
	return total;
}

size_t xrMemory::mem_usage(size_t* pBlocksUsed, size_t* pBlocksFree)
{
	return mem_usage_impl((HANDLE)_get_heap_handle(), pBlocksUsed, pBlocksFree);
}
