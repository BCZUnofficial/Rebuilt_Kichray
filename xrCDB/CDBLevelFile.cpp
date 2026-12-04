// Disk codec built with local unwind support. The engine boundary uses only POD
// and callbacks; allocation failure here leaves the ordinary OPCODE builder usable.
#include "CDBLevelFile.h"
#include "../xrCore/xrDiskCache.h"
#include "../xrCore/xrCpuTasks.h"
#include <new>
#include <cstring>

namespace cform_cache
{
struct Header
{
    uint32_t magic, version, count;
    char key[64], checksum[64];
};
static_assert(sizeof(Record)==32 && sizeof(Header)==140,"CFORM cache disk layout changed");
static const uint32_t magic=0x31424358u; // XCB1
static const size_t max_bytes=192u*1024u*1024u;

bool CanStore(uint32_t nodes)
{
    return nodes && nodes<=(max_bytes-sizeof(Header))/sizeof(Record);
}

bool Key(const Span* spans,size_t count,char (&output)[65])
{
    output[0]=0;
    try {
        xr_disk_cache::Hash hash;
        for (size_t i=0;i<count;++i)
            if (!hash.Add(spans[i].data,spans[i].size)) return false;
        const std::string key=hash.Finish();
        if (key.size()!=64) return false;
        memcpy(output,key.c_str(),65);
        return true;
    } catch (const std::bad_alloc&) { return false; }
}

static bool Finite(float v)
{
    uint32_t bits;
    memcpy(&bits,&v,sizeof(bits));
    return (bits & 0x7f800000u)!=0x7f800000u;
}

static bool Link(uint32_t encoded,uint32_t parent,uint32_t count,
                 std::vector<unsigned char>& depth,std::vector<unsigned char>& primitives)
{
    const uint32_t index=encoded>>1;
    if (encoded & 1u) {
        if (index>=count+1) return false;
        const unsigned char bit=static_cast<unsigned char>(1u<<(index%8));
        if (primitives[index/8]&bit) return false;
        primitives[index/8]|=bit;
    } else {
        // Children follow the parent in OPCODE order. Each internal node has
        // exactly one incoming edge. Bound depth for the recursive colliders.
        if (index<=parent || index>=count || depth[index] || depth[parent]>=128) return false;
        depth[index]=static_cast<unsigned char>(depth[parent]+1);
    }
    return true;
}

static bool ValidTree(const unsigned char* bytes,uint32_t count)
{
    std::vector<unsigned char> depth(count,0),primitives((size_t(count)+8)/8,0);
    depth[0]=1;
    for (uint32_t i=0;i<count;++i) {
        Record r;
        memcpy(&r,bytes+size_t(i)*sizeof(r),sizeof(r));
        if (!depth[i]) return false;
        for (unsigned axis=0;axis<3;++axis)
            if (!Finite(r.center[axis]) || !Finite(r.extents[axis]) || r.extents[axis]<0) return false;
        if (!Link(r.positive,i,count,depth,primitives) || !Link(r.negative,i,count,depth,primitives)) return false;
    }
    return true;
}

namespace
{
constexpr uint32_t MinParallelRecords = 32768;

int64_t Ticks()
{
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

class RecordChecksum
{
    const unsigned char* records;
    size_t size;
    const char* expected;
    ValidationMetrics* metrics;
    DWORD owner;
    xr_cpu_tasks::Task task;
    bool pending = false;
    bool matches = false;

    static void __cdecl Calculate(void* context) noexcept
    {
        auto& self = *static_cast<RecordChecksum*>(context);
        const int64_t start = self.metrics ? Ticks() : 0;
        try {
            const std::string digest = xr_disk_cache::Digest(self.records, self.size);
            self.matches = digest.size() == 64 && memcmp(self.expected, digest.data(), 64) == 0;
        } catch (const std::bad_alloc&) {
            self.matches = false;
        }
        if (self.metrics) {
            self.metrics->checksum_ticks = Ticks() - start;
            self.metrics->worker_checksum = GetCurrentThreadId() != self.owner;
        }
    }

public:
    RecordChecksum(const unsigned char* data, size_t bytes, const char* checksum, ValidationMetrics* timings)
        : records(data), size(bytes), expected(checksum), metrics(timings),
          owner(timings ? GetCurrentThreadId() : 0) {}

    ~RecordChecksum()
    {
        // A bad tree or an allocation failure can abandon validation mid-read.
        // Retire this ticket before its input or the caller's metrics go away.
        if (pending) xr_cpu_tasks::Cancel(task);
    }

    bool Start()
    {
        pending = xr_cpu_tasks::Submit(task, Calculate, this);
        if (metrics) metrics->submitted = pending;
        return pending;
    }

    bool Finish()
    {
        if (pending) {
            const int64_t start = metrics ? Ticks() : 0;
            xr_cpu_tasks::Wait(task);
            if (metrics) metrics->wait_ticks = Ticks() - start;
            pending = false;
        } else {
            Calculate(this);
        }
        return matches;
    }
};

bool ValidateRecords(const unsigned char* records,uint32_t count,const char* expected,
                     bool parallel,ValidationMetrics* metrics)
{
    RecordChecksum checksum(records, size_t(count) * sizeof(Record), expected, metrics);
    const bool submitted = parallel && count >= MinParallelRecords &&
                           xr_cpu_tasks::BackgroundAvailable() && checksum.Start();
    if (!submitted && !checksum.Finish()) return false;
    const int64_t start = metrics ? Ticks() : 0;
    const bool valid = ValidTree(records, count);
    if (metrics) metrics->tree_ticks = Ticks() - start;
    return valid && (!submitted || checksum.Finish());
}
}

bool Read(const char* path,const char* key,uint32_t count,void* model,
          bool (*restore)(void*,const unsigned char*,uint32_t),bool parallel,ValidationMetrics* metrics)
{
    if (metrics) *metrics = {};
    if (!CanStore(count) || !key[0]) return false;
    const size_t length=sizeof(Header)+size_t(count)*sizeof(Record);
    try {
        std::vector<unsigned char> bytes;
        if (!xr_disk_cache::Read(path,length,bytes) || bytes.size()!=length) return false;
        Header h;
        memcpy(&h,bytes.data(),sizeof(h));
        if (h.magic!=magic || h.version!=version || h.count!=count || memcmp(h.key,key,64)) return false;
        const unsigned char* records=bytes.data()+sizeof(h);
        if (!ValidateRecords(records,count,h.checksum,parallel,metrics)) return false;
        return restore(model,records,count);
    } catch (const std::bad_alloc&) { return false; }
}

bool Write(const char* path,const char* key,uint32_t count,const void* nodes,
           void (*encode)(const void*,unsigned char*,uint32_t))
{
    if (!CanStore(count) || !key[0]) return false;
    try {
        std::vector<unsigned char> bytes(sizeof(Header)+size_t(count)*sizeof(Record));
        unsigned char* records=bytes.data()+sizeof(Header);
        encode(nodes,records,count);
        const std::string digest=xr_disk_cache::Digest(records,bytes.size()-sizeof(Header));
        if (digest.size()!=64) return false;
        Header h={magic,version,count};
        memcpy(h.key,key,64);
        memcpy(h.checksum,digest.data(),64);
        memcpy(bytes.data(),&h,sizeof(h));
        return xr_disk_cache::Publish(path,bytes.data(),bytes.size());
    } catch (const std::bad_alloc&) { return false; }
}
}
