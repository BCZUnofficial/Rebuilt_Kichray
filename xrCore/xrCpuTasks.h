#pragma once

// Shared by the engine and renderer DLLs, including pure CPU translation units.
#if defined(XRCORE_STATIC) || defined(KR_STATIC_SERVICES)
# define XR_CPU_TASK_API
#elif defined(XRCORE_EXPORTS)
# define XR_CPU_TASK_API __declspec(dllexport)
#else
# define XR_CPU_TASK_API __declspec(dllimport)
#endif

namespace xr_cpu_tasks
{
using Callback = void (__cdecl *)(void*);

#pragma pack(push, 8)
// Store the nonmovable ticket with its callback context. The owner must Wait or
// Cancel before destroying either. Only the owner resubmits a completed ticket.
class Task
{
    friend struct Scheduler;
    enum State : unsigned { Idle, Queued, Running, QueuedBackground };
    State state = Idle;
    Task* previous = nullptr;
    Task* next = nullptr;
    Callback callback = nullptr;
    void* context = nullptr;
public:
    Task() = default;
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
};
#pragma pack(pop)

// xrCore starts the executor after CPU initialization and joins it before
// tearing down services. With zero workers, Wait executes the selected job.
XR_CPU_TASK_API void Start(unsigned workers);
XR_CPU_TASK_API void Stop();
XR_CPU_TASK_API unsigned WorkerCount();
// Includes workers configured for lazy creation. Optional background callbacks
// run behind foreground work, on at most one worker. Stop drops unstarted ones.
// SubmitBackground verifies thread creation. A non-worker Wait only observes
// completion; pool callbacks must never wait for optional background work.
XR_CPU_TASK_API bool BackgroundAvailable();
XR_CPU_TASK_API bool SubmitBackground(Task&, Callback, void*);
// When rejected, the callback has not run. Accepted callbacks must not throw.
XR_CPU_TASK_API bool Submit(Task&, Callback, void*);
XR_CPU_TASK_API bool Ready(const Task&);
// Both operations are full lifetime barriers. Wait may help only this ticket.
// A callback may wait for children, never for itself or a dependent ancestor.
XR_CPU_TASK_API void Wait(Task&);
XR_CPU_TASK_API void Cancel(Task&);
}

#undef XR_CPU_TASK_API
