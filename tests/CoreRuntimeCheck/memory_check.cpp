#include "memory_check.h"
#include "xrCore/xrCore.h"
#include "xrCore/xrMemory_layout.h"
#include <cstdint>
#include <cstdio>

namespace
{
unsigned char* early_block;

bool aligned(const void* ptr)
{
	return ptr && (reinterpret_cast<uintptr_t>(ptr) & 15) == 0;
}

bool require(bool condition, const char* name)
{
	if (!condition) std::fprintf(stderr, "memory check failed: %s\n", name);
	return condition;
}

unsigned char pattern(size_t index)
{
	return static_cast<unsigned char>(index * 37 + 19);
}

bool carries(const unsigned char* ptr, size_t count)
{
	for (size_t i = 0; i < count; ++i)
		if (ptr[i] != pattern(i)) return false;
	return true;
}

bool sized_realloc(size_t from, size_t to)
{
	auto* p = static_cast<unsigned char*>(xr_malloc(from));
	if (!require(aligned(p), "allocation alignment")) return false;
	for (size_t i = 0; i < from; ++i) p[i] = pattern(i);
	auto* q = static_cast<unsigned char*>(xr_realloc(p, to));
	if (!q) {
		xr_free(p);
		return require(false, "resize");
	}
	const bool ok = aligned(q) && carries(q, from < to ? from : to);
	xr_free(q);
	return require(ok && q == NULL, "resize contents, alignment and release");
}
}

bool check_memory_early()
{
	if (!require(!early_block, "previous early block released")) return false;
	early_block = static_cast<unsigned char*>(xr_realloc(NULL, 3));
	if (!require(aligned(early_block) && early_block[-1] == mem_generic, "generic allocation before Core")) return false;
	for (size_t i = 0; i < 3; ++i) early_block[i] = pattern(i);
	if (!sized_realloc(11, 37) || !sized_realloc(4097, 0)) return false;
	std::printf("memory_before_init=generic size=3 ptr=%p\n", static_cast<void*>(early_block));
	return true;
}

bool check_memory_ready()
{
	auto* grown = static_cast<unsigned char*>(xr_realloc(early_block, 386));
	if (!require(aligned(grown) && grown[-1] != mem_generic && carries(grown, 3), "early allocation grown into pool"))
		return false;
	early_block = NULL;
	xr_free(grown);
	for (u32 index = 0; index < mem_pools_count; ++index) {
		const size_t next_class = (index + 1) * mem_pools_ebase;
		for (size_t bytes = next_class - 2; bytes <= next_class; ++bytes) {
			auto* p = static_cast<unsigned char*>(xr_malloc(bytes));
			const u32 index_after_header = bytes == next_class - 2 ? index : index + 1;
			const u32 expected = index_after_header < mem_pools_count ? index_after_header : mem_generic;
			if (!require(aligned(p) && p[-1] == expected, "pool boundary and alignment"))
				return false;
			memset(p, 0xa5, bytes);
			xr_free(p);
		}
	}
	if (!sized_realloc(0, 0) || !sized_realloc(38, 35) || !sized_realloc(35, 863) ||
		!sized_realloc(864, 14) || !sized_realloc(2048, 2059) || !sized_realloc(8193, 907))
		return false;

	// The string is allocated inside xrCore and resized/freed by a DLL consumer.
	char* from_core = xr_strdup("from xrCore");
	if (!require(from_core && strcmp(from_core, "from xrCore") == 0, "DLL-owned allocation")) return false;
	if (!require(!xr_realloc(from_core, size_t(-1)) && !xr_realloc(from_core, size_t(-2)) &&
		strcmp(from_core, "from xrCore") == 0, "failure preserves old contents")) return false;
	xr_free(from_core);
	size_t total = 0;
	if (!require(xr_memory_layout::block_size(size_t(-6), 4, total) && total == size_t(-1) &&
		!xr_memory_layout::block_size(size_t(-5), 4, total) && !xr_malloc(size_t(-1)) &&
		!xr_alloc<u64>(size_t(-1) / sizeof(u64) + 1), "header, footer and typed-count overflow")) return false;

	const size_t bytes = 65537;
	auto* data = static_cast<unsigned char*>(xr_malloc(bytes));
	if (!require(aligned(data), "generic buffer alignment")) return false;
	for (size_t i = 0; i < bytes; ++i) data[i] = pattern(i);
	const auto address = reinterpret_cast<uintptr_t>(data);
	bool ok = carries(data, bytes);
#ifdef _WIN64
	const size_t wraps_u32_pool_index = (size_t(1) << 32) * mem_pools_ebase;
	ok = ok && address > UINT32_MAX && xr_memory_layout::pool(wraps_u32_pool_index) == mem_generic;
#endif
	std::printf("memory_buffer=%p bytes=%zu above_4GiB=%d pool_classes=%u\n",
		static_cast<void*>(data), bytes, static_cast<int>(address > UINT32_MAX), mem_pools_count);
	xr_free(data);
	if (!require(ok, "buffer address, contents and full-width pool selection")) return false;

	static_assert(sizeof(decltype(Memory.mem_usage())) == sizeof(size_t), "heap byte count width");
	HANDLE private_heap = HeapCreate(0, 0, 0);
	if (!require(private_heap != NULL, "private statistics heap")) return false;
	const size_t before = mem_usage_impl(private_heap, NULL, NULL);
	void* allocation = HeapAlloc(private_heap, 0, bytes);
	size_t used = 0;
	const size_t after = mem_usage_impl(private_heap, &used, NULL);
	ok = allocation && after >= before && after - before >= bytes && used >= 1024;
	HeapDestroy(private_heap);
	const size_t current = Memory.mem_usage();
	std::printf("memory_usage_bytes=%zu private_heap_delta=%zu boundary_checks=pass\n", current, after - before);
	return require(ok && current > 0, "heap statistics");
}
