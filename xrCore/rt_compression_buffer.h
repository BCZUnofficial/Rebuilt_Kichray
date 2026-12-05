#pragma once

// LZO1X encoders do not take a destination capacity. A caller may still offer
// a smaller buffer if the actual compressed result fits it (network packets).
class LzoCompressionBuffer {
    void* dest_;
    u32 capacity_;
    void* scratch_;
    void* output_;

public:
    LzoCompressionBuffer(void* dest, u32 capacity, u32 input_size)
        : dest_(dest), capacity_(capacity), scratch_(0), output_(0)
    {
        const u32 bound = rtc_csize(input_size);
        if (!bound || !dest || !capacity) return;
        if (bound <= capacity) output_ = dest;
        else output_ = scratch_ = xr_malloc(bound);
    }

    ~LzoCompressionBuffer() { if (scratch_) xr_free(scratch_); }
    void* data() const { return output_; }
    u32 finish(int status, size_t size) const
    {
        if (status != LZO_E_OK || size > capacity_) return 0;
        if (scratch_) memcpy(dest_, scratch_, size);
        return static_cast<u32>(size);
    }
};
