#include "xrCpuTasks.h"
#include <condition_variable>
#include <mutex>
#include <process.h>
#include <windows.h>
#include <xmmintrin.h>
#ifdef _M_X64
#include "xrThreadCOM.h"
#endif

// These are the same engine entry points used by thread_spawn.
void thread_name(const char*);
void _initialize_cpu_thread();

namespace xr_cpu_tasks
{
namespace
{
struct FPMode
{
#if defined(_M_IX86)
    unsigned short control;
#endif
    bool hasSSE;
    unsigned mxcsr;

    void Capture()
    {
#if defined(_M_IX86)
        unsigned short cw;
        __asm fnstcw cw
        control = cw;
        hasSSE = IsProcessorFeaturePresent(PF_XMMI_INSTRUCTIONS_AVAILABLE) != FALSE;
#else
        hasSSE = true;
#endif
        mxcsr = hasSSE ? (_mm_getcsr() & ~_MM_EXCEPT_MASK) : 0;
    }
};

// Some callbacks change x87 precision or SSE rounding/denormal modes. Scope
// the engine's startup mode around a whole task, including caller assistance.
// A nested wait restores the enclosing task's settings and accrued exceptions.
struct ScopedFP
{
#if defined(_M_IX86)
    unsigned char environment[28];
#endif
    const bool hasSSE;
    const unsigned mxcsr;

    explicit ScopedFP(const FPMode& mode) : hasSSE(mode.hasSSE), mxcsr(hasSSE ? _mm_getcsr() : 0)
    {
#if defined(_M_IX86)
        unsigned char* saved = environment;
        unsigned short cw = mode.control;
        __asm mov eax, saved
        __asm fnstenv [eax]
        __asm fnclex
        __asm fldcw cw
#endif
        if (hasSSE) _mm_setcsr(mode.mxcsr);
    }

    ~ScopedFP()
    {
#if defined(_M_IX86)
        const unsigned char* saved = environment;
        __asm mov eax, saved
        __asm fldenv [eax]
#endif
        if (hasSSE) _mm_setcsr(mxcsr);
    }
};
}

struct Scheduler
{
    using Lock = std::unique_lock<std::mutex>;
    static const unsigned MaxWorkers = 2;
    std::mutex mutex;
    std::condition_variable available, finished;
    HANDLE threads[MaxWorkers] = {};
    unsigned threadCount = 0;
    unsigned requested = 0;
    unsigned running = 0;
    Task* first = nullptr;
    Task* last = nullptr;
    Task* firstBackground = nullptr;
    unsigned backgroundRunning = 0;
    bool accepting = false;
    FPMode normal = {};

    void Unlink(Task& task)
    {
        if (firstBackground == &task) firstBackground = task.next;
        if (task.previous) task.previous->next = task.next;
        else first = task.next;
        if (task.next) task.next->previous = task.previous;
        else last = task.previous;
        task.previous = task.next = nullptr;
    }

    void Retire(Task& task)
    {
        task.callback = nullptr;
        task.context = nullptr;
        task.state = Task::Idle;
        finished.notify_all();
    }

    void Run(Task& task, Lock& lock) noexcept
    {
        const bool background = task.state == Task::QueuedBackground;
        if (background) ++backgroundRunning;
        Unlink(task);
        task.state = Task::Running;
        ++running;
        lock.unlock();
        {
            ScopedFP fp(normal);
            task.callback(task.context);
        }
        lock.lock();
        --running;
        if (background) {
            --backgroundRunning;
            available.notify_one();
        }
        Retire(task);
    }

    static unsigned __stdcall Worker(void* argument)
    {
#ifdef _M_X64
        xrThreadCOM com;
#endif
        Scheduler& pool = *static_cast<Scheduler*>(argument);
        thread_name("X-Ray CPU worker");
        _initialize_cpu_thread();
        Lock lock(pool.mutex);
        for (;;) {
            pool.available.wait(lock, [&pool] {
                return !pool.accepting || (pool.first && (pool.first != pool.firstBackground || !pool.backgroundRunning));
            });
            if (!pool.first || (!pool.accepting && pool.first == pool.firstBackground)) return 0;
            pool.Run(*pool.first, lock);
        }
    }

    bool Submit(Task& task, Callback callback, void* context, bool needsWorker)
    {
        Lock lock(mutex);
        if (!accepting || !callback || task.state != Task::Idle) return false;
        if (requested) {
            // Some SDK plugins initialize xrCore from DllMain and never submit
            // any work. Create threads on first use, outside those lifetimes.
            StartWorkers();
        }
        if (needsWorker && !threadCount) return false;
        task.callback = callback;
        task.context = context;
        task.state = needsWorker ? Task::QueuedBackground : Task::Queued;
        // Keep FIFO order in each class. Regular work goes before the first
        // speculative task, including when a worker is already decoding audio.
        task.next = needsWorker ? nullptr : firstBackground;
        task.previous = task.next ? task.next->previous : last;
        if (task.previous) task.previous->next = &task;
        else first = &task;
        if (task.next) task.next->previous = &task;
        else last = &task;
        if (needsWorker && !firstBackground) firstBackground = &task;
        available.notify_one();
        return true;
    }

    bool Ready(const Task& task)
    {
        Lock lock(mutex);
        return task.state == Task::Idle;
    }

    void Barrier(Task& task, bool cancel)
    {
        Lock lock(mutex);
        if (cancel && (task.state == Task::Queued || task.state == Task::QueuedBackground)) {
            Unlink(task);
            Retire(task);
        } else if (task.state == Task::Queued) {
            Run(task, lock);
        } else {
            finished.wait(lock, [&task] {return task.state == Task::Idle;});
        }
    }

    void Start(unsigned count)
    {
        Lock lock(mutex);
        if (accepting) return;
        normal.Capture();
        accepting = true;
        requested = count < MaxWorkers ? count : MaxWorkers;
    }

    void StartWorkers()
    {
        for (unsigned i = 0; i < requested; ++i) {
            HANDLE handle = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, Worker, this, 0, nullptr));
            if (!handle) break;
            threads[threadCount++] = handle;
        }
        requested = 0;
    }

    void Stop()
    {
        Lock lock(mutex);
        accepting = false;
        available.notify_all();
        while (first) {
            if (first != firstBackground) Run(*first, lock);
            else {
                Task* unused = first;
                Unlink(*unused);
                Retire(*unused);
            }
        }
        finished.wait(lock, [this] {return !running;});
        // Lifecycle calls are owned by xrCore. Workers may still be acquiring
        // the lock to observe stopping, so release it before the native join.
        const unsigned count = threadCount;
        threadCount = 0;
        lock.unlock();
        for (unsigned i = 0; i < count; ++i) {
            WaitForSingleObject(threads[i], INFINITE);
            CloseHandle(threads[i]);
            threads[i] = nullptr;
        }
    }
};

static Scheduler pool;

void Start(unsigned workers) { pool.Start(workers); }
void Stop() { pool.Stop(); }
unsigned WorkerCount()
{
    Scheduler::Lock lock(pool.mutex);
    return pool.threadCount;
}
bool BackgroundAvailable()
{
    Scheduler::Lock lock(pool.mutex);
    return pool.accepting && (pool.requested || pool.threadCount);
}
bool SubmitBackground(Task& task, Callback callback, void* context) {return pool.Submit(task, callback, context, true);}
bool Submit(Task& task, Callback callback, void* context) {return pool.Submit(task, callback, context, false);}
bool Ready(const Task& task) {return pool.Ready(task);}
void Wait(Task& task) {pool.Barrier(task, false);}
void Cancel(Task& task) {pool.Barrier(task, true);}
}
