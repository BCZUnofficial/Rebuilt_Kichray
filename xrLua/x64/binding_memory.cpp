#include "xrCore.h"
#include <luabind/config.hpp>

namespace {
void* __cdecl allocate_binding(void*, const void* old, size_t size)
{
    void* block = const_cast<void*>(old);
    if (!size) {
        xr_free(block);
        return nullptr;
    }
    return block ? xr_realloc(block, size) : xr_malloc(size);
}
}

luabind::memory_allocation_function_pointer luabind::allocator = allocate_binding;
luabind::memory_allocation_function_parameter luabind::allocator_parameter = nullptr;
