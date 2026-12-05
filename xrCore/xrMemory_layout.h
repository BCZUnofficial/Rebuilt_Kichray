#pragma once

// The pool header is one byte immediately before the aligned caller address.
namespace xr_memory_layout
{
	inline bool block_size(size_t payload, size_t footer, size_t& total)
	{
		if (footer == size_t(-1) || payload > size_t(-1) - 1 - footer)
			return false;
		total = 1 + payload + footer;
		return true;
	}

	inline u32 pool(size_t total)
	{
		const size_t index = total / mem_pools_ebase;
		return index < mem_pools_count ? static_cast<u32>(index) : mem_generic;
	}
}
