#pragma once
#include <windows.h>
#include <cstdint>
class NativeDeviceDX11;

// Native occlusion and the source two-event frame throttle. Call at the exact
// source positions; rendering volume/caster geometry is the caller's task.
class NativeWorldQueriesDX11
{
public:
    struct Statistics {std::uint64_t issued,culled,polls,timeouts;};
    NativeWorldQueriesDX11(NativeDeviceDX11&,bool enabled);
    ~NativeWorldQueriesDX11();
    HRESULT Create(std::uint32_t capacity=2*768,bool source_reset=false);
    void Destroy(bool source_reset=false);
    HRESULT Begin(std::uint32_t& id,std::uint32_t& source_order);
    // Local visibility has its own pool, grown by demand once per frame.
    // S_FALSE on exhaustion
    // leaves both outputs untouched and the source caster pool available.
    HRESULT TryBegin(std::uint32_t& id,std::uint32_t& source_order);
    HRESULT EndLocal(std::uint32_t& id);
    HRESULT End(std::uint32_t& id);
    HRESULT Get(std::uint32_t& id,std::uint32_t& fragments);
    // TryGet consumes only a ready result. S_FALSE and errors retain ownership.
    HRESULT TryGet(std::uint32_t& id,std::uint32_t& fragments);
    HRESULT Discard(std::uint32_t& id); // End must already have been submitted.
    HRESULT WaitPreviousFrame();
    HRESULT IssueNextFrameEvent();
    HRESULT SynchronizeFrame();
    void SetWaitSleep(std::uint32_t milliseconds);
    Statistics ReadStatistics()const;
    const char* LastDiagnostic()const;
private:
    struct Impl;Impl* impl_;
    NativeWorldQueriesDX11(const NativeWorldQueriesDX11&)=delete;
    NativeWorldQueriesDX11& operator=(const NativeWorldQueriesDX11&)=delete;
};
