#pragma once

// Pure CPU translation units can use exception handling without importing
// xrCore's Release exception-policy macros. Their STL allocations still use
// the engine allocator, including when ownership crosses a TU boundary.
#include <cstddef>
#include <new>

void* NativeCPUAllocate(std::size_t size);
void NativeCPUFree(void* pointer) noexcept;

// Engine TUs already obtain the equivalent overrides from xrMemory.h.
// Define this only in the bridge implementation or a test's engine-side TU.
#ifndef NATIVE_CPU_ALLOCATION_ENGINE_SIDE
inline void* operator new(std::size_t size) { return NativeCPUAllocate(size ? size : 1); }
inline void* operator new[](std::size_t size) { return NativeCPUAllocate(size ? size : 1); }
inline void operator delete(void* pointer) noexcept { NativeCPUFree(pointer); }
inline void operator delete[](void* pointer) noexcept { NativeCPUFree(pointer); }
#if defined(__cpp_sized_deallocation) || (defined(_MSC_VER) && _MSC_VER >= 1900)
inline void operator delete(void* pointer, std::size_t) noexcept { NativeCPUFree(pointer); }
inline void operator delete[](void* pointer, std::size_t) noexcept { NativeCPUFree(pointer); }
#endif
#endif
