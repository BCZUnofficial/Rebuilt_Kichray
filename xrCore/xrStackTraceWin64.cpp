#include "stdafx.h"
#include <dbghelp.h>

// Each caller consumes its own snapshot after the DbgHelp lock is released.
thread_local char g_stackTrace[64][512];
thread_local int g_stackTraceCount;

namespace {
SRWLOCK symbol_lock = SRWLOCK_INIT;
bool symbols_ready;

void collect_stack(CONTEXT context)
{
    g_stackTraceCount = 0;
    if (!TryAcquireSRWLockExclusive(&symbol_lock))
        return;

    HANDLE process = GetCurrentProcess();
    if (!symbols_ready) {
        SymSetOptions(SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS);
        symbols_ready = SymInitialize(process, NULL, TRUE) != FALSE;
    }

    STACKFRAME64 frame = {};
    frame.AddrPC = {context.Rip, 0, AddrModeFlat};
    frame.AddrStack = {context.Rsp, 0, AddrModeFlat};
    frame.AddrFrame = {context.Rbp, 0, AddrModeFlat};
    while (frame.AddrPC.Offset && g_stackTraceCount < _countof(g_stackTrace)) {
        char* line = g_stackTrace[g_stackTraceCount++];
        alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + MAX_SYM_NAME] = {};
        SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(storage);
        symbol->SizeOfStruct = sizeof(*symbol);
        symbol->MaxNameLen = MAX_SYM_NAME;
        DWORD64 displacement = 0;
        if (symbols_ready && SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol))
            _snprintf_s(line, sizeof(g_stackTrace[0]), _TRUNCATE, "%016llX %s + 0x%llX",
                frame.AddrPC.Offset, symbol->Name, displacement);
        else
            sprintf_s(line, sizeof(g_stackTrace[0]), "%016llX", frame.AddrPC.Offset);

        const DWORD64 prev_pc = frame.AddrPC.Offset, prev_sp = frame.AddrStack.Offset;
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context,
                NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL))
            break;
        // The first step can reproduce the captured frame before unwinding.
        if (frame.AddrPC.Offset == prev_pc && frame.AddrStack.Offset == prev_sp) {
            if (g_stackTraceCount != 1)
                break;
            if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context,
                    NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL))
                break;
        }
    }
    ReleaseSRWLockExclusive(&symbol_lock);
}
}

void BuildStackTrace()
{
    CONTEXT context = {};
    RtlCaptureContext(&context);
    collect_stack(context);
}

void BuildStackTrace(EXCEPTION_POINTERS* exception)
{
    collect_stack(*exception->ContextRecord);
}

bool WriteCoreMiniDump(HANDLE file, EXCEPTION_POINTERS* exception)
{
    if (!TryAcquireSRWLockExclusive(&symbol_lock))
        return false;
    MINIDUMP_EXCEPTION_INFORMATION origin = {GetCurrentThreadId(), exception, FALSE};
    BOOL written = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal, &origin, NULL, NULL);
    ReleaseSRWLockExclusive(&symbol_lock);
    return written != FALSE;
}

void CloseCoreSymbols()
{
    AcquireSRWLockExclusive(&symbol_lock);
    if (symbols_ready) {
        SymCleanup(GetCurrentProcess());
        symbols_ready = false;
    }
    ReleaseSRWLockExclusive(&symbol_lock);
}
