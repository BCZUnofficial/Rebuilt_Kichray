#pragma once

// Include after the normal engine/core PCH. No renderer dependency.
namespace xr_load_metrics
{
enum Phase
{
    DdsRead, DdsParse, DdsNormalize, DdsGpuCreate,
    PrefetchObjects, PrefetchModels, PrefetchTextures,
    HeapWalk, Compact, FullDump, PhaseCount
};

class XRCORE_API Scope
{
    Phase phase;
    long long start;
    int previousParent;
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
public:
    explicit Scope(Phase phase);
    Scope(Phase phase, bool enabled);
    ~Scope();
};

class XRCORE_API TempBytes
{
    unsigned long long current;
    TempBytes(const TempBytes&) = delete;
    TempBytes& operator=(const TempBytes&) = delete;
public:
    explicit TempBytes(unsigned long long bytes = 0);
    ~TempBytes();
    void Set(unsigned long long bytes);
};

XRCORE_API void Copied(unsigned long long bytes);
XRCORE_API void Retained(long long cpuDelta, long long gpuDelta);
XRCORE_API bool Enabled();
XRCORE_API bool Full();
XRCORE_API unsigned long long PrivateBytes();
XRCORE_API void Begin(const char* kind);
XRCORE_API void Snapshot(const char* point, bool scanFreeRegions = false);
XRCORE_API void FirstFrame(unsigned frame);
XRCORE_API bool WaitingForFrame();
}
