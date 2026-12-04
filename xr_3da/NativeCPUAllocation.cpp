#include "stdafx.h"
#define NATIVE_CPU_ALLOCATION_ENGINE_SIDE
#include "NativeCPUAllocation.h"

void* NativeCPUAllocate(std::size_t size)
{
#ifdef DEBUG_MEMORY_NAME
    return Memory.mem_alloc(size ? size : 1, "C++ NEW");
#else
    return Memory.mem_alloc(size ? size : 1);
#endif
}
void NativeCPUFree(void* pointer) noexcept
{
    xr_free(pointer);
}

