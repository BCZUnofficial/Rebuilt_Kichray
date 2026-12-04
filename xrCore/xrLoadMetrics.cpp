#include "stdafx.h"
#include "xrLoadMetrics.h"
#include <psapi.h>

#pragma comment(lib, "psapi.lib")

namespace xr_load_metrics
{
namespace
{
typedef unsigned long long Bytes;
enum { ParentCount = 4, DdsCount = 4 };
const char* const parents[ParentCount] = {"outside_prefetch", "objects", "models", "upload"};
const char* const phases[PhaseCount] = {"read", "parse", "normalize", "gpu_create",
    "objects", "models", "upload", "heap_walk", "compact", "full_dump"};
thread_local int parent = 0;

long long Ticks()
{
    LARGE_INTEGER value;
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

double Milliseconds(long long ticks)
{
    static const double factor = [] {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        return 1000.0 / frequency.QuadPart;
    }();
    return ticks * factor;
}

struct Timing
{
    long long ticks;
    unsigned count;
};

struct Totals
{
    Timing timing[PhaseCount];
    Timing dds[ParentCount][DdsCount];
    Bytes copied, tempPeak, commitPeak;
};

struct Counters
{
    CRITICAL_SECTION lock;
    Totals load;
    Bytes temp, cpu, gpu;
    long long start;
    unsigned sequence;
    bool waiting;
    Counters() : load(), temp(0), cpu(0), gpu(0), start(0), sequence(0), waiting(false)
    { InitializeCriticalSection(&lock); }
    ~Counters() { DeleteCriticalSection(&lock); }
};

Counters& State() { static Counters value; return value; }
class Guard
{
    CRITICAL_SECTION& section;
public:
    explicit Guard(Counters& c) : section(c.lock) { EnterCriticalSection(&section); }
    ~Guard() { LeaveCriticalSection(&section); }
};

int Mode()
{
    // Core.Params is lower case and initialized before the resource backend.
    static const int mode = strstr(Core.Params, "-load_metrics_full") ? 2 :
        (strstr(Core.Params, "-load_metrics") ? 1 : 0);
    return mode;
}

bool ProcessMemory(PROCESS_MEMORY_COUNTERS_EX& m)
{
    m.cb = sizeof(m);
    return GetProcessMemoryInfo(GetCurrentProcess(),
        reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&m), sizeof(m)) != FALSE;
}

Bytes LargestFree()
{
    // A 4-GiB end address wraps on Win32. Keep the cursor wide.
    Bytes cursor = 0, largest = 0;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const Bytes limit = reinterpret_cast<UINT_PTR>(si.lpMaximumApplicationAddress);
    MEMORY_BASIC_INFORMATION region;
    while (cursor <= limit && VirtualQuery(reinterpret_cast<const void*>(
        static_cast<UINT_PTR>(cursor)), &region, sizeof(region)) == sizeof(region))
    {
        if (region.State == MEM_FREE && region.RegionSize > largest)
            largest = region.RegionSize;
        const Bytes next = static_cast<Bytes>(reinterpret_cast<UINT_PTR>(region.BaseAddress)) +
            region.RegionSize;
        if (next <= cursor) break;
        cursor = next;
    }
    return largest;
}
} // namespace

bool Enabled() { return Mode() != 0; }
bool Full() { return Mode() == 2; }

Scope::Scope(Phase p) : Scope(p, true) {}
Scope::Scope(Phase p, bool enabled) : phase(p), start(0), previousParent(0)
{
    if (!enabled || !Enabled()) return;
    previousParent = parent;
    if (phase >= PrefetchObjects && phase <= PrefetchTextures)
        parent = phase - PrefetchObjects + 1;
    start = Ticks();
}

Scope::~Scope()
{
    if (!start) return;
    const long long elapsed = Ticks() - start;
    Counters& c = State();
    Guard guard(c);
    if (phase < DdsCount)
    {
        Timing& sub = c.load.dds[parent][phase];
        sub.ticks += elapsed;
        ++sub.count;
    }
    Timing& t = c.load.timing[phase];
    t.ticks += elapsed;
    ++t.count;
    parent = previousParent;
}

TempBytes::TempBytes(Bytes bytes) : current(0) { Set(bytes); }
TempBytes::~TempBytes() { Set(0); }
void TempBytes::Set(Bytes bytes)
{
    if (bytes == current || !Enabled()) return;
    Counters& c = State();
    Guard guard(c);
    c.temp = c.temp - current + bytes;
    if (c.temp > c.load.tempPeak) c.load.tempPeak = c.temp;
    current = bytes;
}

void Copied(Bytes bytes)
{
    if (!Enabled()) return;
    Counters& c = State();
    Guard guard(c);
    c.load.copied += bytes;
}

void Retained(long long cpuDelta, long long gpuDelta)
{
    if (!Enabled()) return;
    Counters& c = State();
    Guard guard(c);
    c.cpu += cpuDelta;
    c.gpu += gpuDelta;
}

Bytes PrivateBytes()
{
    PROCESS_MEMORY_COUNTERS_EX m = {};
    return ProcessMemory(m) ? m.PrivateUsage : 0;
}

// Begin, Snapshot and FirstFrame are load-owner operations. Byte deltas and
// nested timers may be reported by other threads. No logging under the lock.
void Begin(const char* kind)
{
    if (!Enabled()) return;
    Counters& c = State();
    {
        Guard guard(c);
        ++c.sequence;
        c.load = Totals();
        c.load.tempPeak = c.temp;
        c.waiting = true;
        c.start = Ticks();
    }
    Msg("* [load_metrics] id=%u event=begin kind=%s mode=%s", c.sequence, kind,
        Full() ? "full" : "quick");
    Snapshot("load_begin", true);
}

void Snapshot(const char* point, bool scanFreeRegions)
{
    if (!Enabled()) return;
    Counters& c = State();
    const long long now = Ticks();
    PROCESS_MEMORY_COUNTERS_EX m = {};
    const bool haveMemory = ProcessMemory(m);
    const Bytes largest = scanFreeRegions ? LargestFree() : 0;
    Totals total;
    Bytes temp, cpu, gpu;
    {
        Guard guard(c);
        if (haveMemory && c.load.commitPeak < m.PrivateUsage)
            c.load.commitPeak = m.PrivateUsage;
        total = c.load;
        temp = c.temp; cpu = c.cpu; gpu = c.gpu;
    }
    Msg("* [load_metrics] id=%u point=%s elapsed_ms=%.3f private_valid=%u private_B=%I64u sampled_peak_private_B=%I64u process_lifetime_peak_pagefile_B=%I64u va_scanned=%u largest_free_B=%I64u normalized_cpu_B=%I64u gpu_estimate_B=%I64u temp_B=%I64u temp_peak_B=%I64u copied_B=%I64u",
        c.sequence, point, c.start ? Milliseconds(now - c.start) : 0.0,
        unsigned(haveMemory), Bytes(m.PrivateUsage), total.commitPeak, Bytes(m.PeakPagefileUsage),
        unsigned(scanFreeRegions), largest, cpu, gpu, temp, total.tempPeak, total.copied);
    Msg("* [load_metrics] id=%u point=%s heap_walk_ms=%.3f heap_walk_calls=%u compact_ms=%.3f compact_calls=%u full_dump_ms=%.3f full_dump_calls=%u",
        c.sequence, point, Milliseconds(total.timing[HeapWalk].ticks), total.timing[HeapWalk].count,
        Milliseconds(total.timing[Compact].ticks), total.timing[Compact].count,
        Milliseconds(total.timing[FullDump].ticks), total.timing[FullDump].count);
}

bool WaitingForFrame() { return Enabled() && State().waiting; }
void FirstFrame(unsigned frame)
{
    if (!WaitingForFrame()) return;
    Counters& c = State();
    c.waiting = false;
    Snapshot("first_control_frame", true);
    Totals total;
    {
        Guard guard(c);
        total = c.load;
    }
    Msg("* [load_metrics] id=%u event=frame frame=%u", c.sequence, frame);
    for (int p = PrefetchObjects; p <= PrefetchTextures; ++p)
        Msg("* [load_metrics] id=%u prefetch=%s ms=%.3f calls=%u", c.sequence,
            phases[p], Milliseconds(total.timing[p].ticks), total.timing[p].count);
    for (unsigned group = 0; group < ParentCount; ++group)
        for (int p = 0; p < DdsCount; ++p)
        {
            const Timing& t = total.dds[group][p];
            Msg("* [load_metrics] id=%u dds_parent=%s phase=%s ms=%.3f calls=%u",
                c.sequence, parents[group], phases[p], Milliseconds(t.ticks), t.count);
        }
}
}
