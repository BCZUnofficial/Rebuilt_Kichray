#pragma once
#include <stddef.h>
#include <stdint.h>

namespace cform_cache
{
static const uint32_t version = 1;
struct Record
{
    float center[3], extents[3];
    uint32_t positive, negative;
};
struct Span { const void* data; size_t size; };
bool Key(const Span* spans, size_t count, char (&output)[65]);
bool CanStore(uint32_t nodes);
// Optional per-read diagnostics, in QueryPerformanceCounter ticks.
struct ValidationMetrics
{
    int64_t checksum_ticks, tree_ticks, wait_ticks;
    bool submitted, worker_checksum;
};
bool Read(const char* path,const char* key,uint32_t count,void* model,
          bool (*restore)(void*,const unsigned char*,uint32_t),
          bool parallel = false, ValidationMetrics* metrics = nullptr);
bool Write(const char* path,const char* key,uint32_t count,const void* nodes,
           void (*encode)(const void*,unsigned char*,uint32_t));
}
