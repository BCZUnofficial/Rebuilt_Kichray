#pragma once
#include <cstdint>

// Optional, engine-independent observations of logical CPU payload in flight.
// No allocator ownership, GPU dependency or global instrumentation state.
namespace native_resource_data
{
struct LoadMetrics
{
    void* context;
    void (*temporary)(void*, std::int64_t delta);
    void (*copied)(void*, std::uint64_t bytes);
};
class PayloadScope
{
    LoadMetrics* metrics;
    std::uint64_t current;
    PayloadScope(const PayloadScope&) = delete;
    PayloadScope& operator=(const PayloadScope&) = delete;
public:
    explicit PayloadScope(LoadMetrics* m, std::uint64_t bytes=0):metrics(m),current(0){Set(bytes);}
    ~PayloadScope(){Set(0);}
    void Set(std::uint64_t bytes)
    {
        if(metrics && metrics->temporary)
            metrics->temporary(metrics->context,static_cast<std::int64_t>(bytes)-static_cast<std::int64_t>(current));
        current=bytes;
    }
};
inline void Copied(LoadMetrics* metrics,std::uint64_t bytes)
{if(metrics && metrics->copied)metrics->copied(metrics->context,bytes);}
}
