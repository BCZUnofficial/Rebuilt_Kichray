#include "xrCore.h"
#include "xrCpuTasks.h"
#include "ppmd_compressor.h"
#include "cpu_check.h"
#include "memory_check.h"

static bool read_game_config()
{
    IReader* reader = FS.r_open("$game_config$", "misc\\level_sound_prefetch.ltx");
    if (!reader)
        return false;
    CInifile config(reader);
    FS.r_close(reader);
    const char* key = "characters_voice\\scenario\\agroprom\\desertir_1";
    return config.line_exist("l01_escape", "wpn_pm") &&
        strcmp(config.r_string("l01_escape", "wpn_pm"), "weapon") == 0 &&
        config.line_exist("l03_agroprom", key) &&
        strcmp(config.r_string("l03_agroprom", key), "voice") == 0;
}

struct WorkerCheck
{
    HANDLE done;
    DWORD thread;
};

static void __cdecl identify_worker(void* argument)
{
    WorkerCheck& check = *static_cast<WorkerCheck*>(argument);
    check.thread = GetCurrentThreadId();
    SetEvent(check.done);
}

static void __cdecl empty_task(void*) {}

static bool check_worker()
{
    WorkerCheck check = {CreateEvent(NULL, FALSE, FALSE, NULL), 0};
    if (!check.done)
        return false;
    xr_cpu_tasks::Task task;
    bool ok = xr_cpu_tasks::Submit(task, identify_worker, &check);
    if (ok) {
        ok = WaitForSingleObject(check.done, 10000) == WAIT_OBJECT_0;
        xr_cpu_tasks::Wait(task);
        ok = ok && check.thread != GetCurrentThreadId() && xr_cpu_tasks::Ready(task);
    }
    CloseHandle(check.done);
    printf("worker main=%lu callback=%lu ok=%d\n", GetCurrentThreadId(), check.thread, ok);
    return ok;
}

static bool check_codecs()
{
    unsigned char source[4096], encoded[8192], decoded[4096];
    for (size_t i = 0; i < sizeof(source); ++i)
        source[i] = static_cast<unsigned char>((i * 13 + (i >> 5)) % 113);
    const u32 size = sizeof(source), capacity = sizeof(encoded);
    const u32 ppm = ppmd_compress(encoded, capacity, source, size);
    if (!ppm || ppm > capacity || ppmd_decompress(decoded, size, encoded, ppm) != size ||
        memcmp(source, decoded, size) != 0)
        return false;
    printf("ppmd bytes=%u crc=%08x\n", ppm, crc32(encoded, ppm));
    const u32 lzo = rtc_compress(encoded, capacity, source, size);
    if (!lzo || lzo > capacity || rtc_decompress(decoded, size, encoded, lzo) != size ||
        memcmp(source, decoded, size) != 0)
        return false;
    const u32 lzo9 = rtc9_compress(encoded, capacity, source, size);
    if (!lzo9 || lzo9 > capacity || rtc9_decompress(decoded, size, encoded, lzo9) != size ||
        memcmp(source, decoded, size) != 0)
        return false;
    printf("lzo bytes=%u lzo9=%u decoded=%u\n", lzo, lzo9, size);
    return true;
}

int main(int argc, char** argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    const bool reference_cpu = argc > 1 && strcmp(argv[1], "-cpu_reference") == 0;
    if (!reference_cpu && !check_memory_early())
        return 1;
    // A second full cycle also checks teardown of the task pool and VFS.
    for (unsigned cycle = 1; cycle <= 2; ++cycle) {
        Core._initialize("corecheck", NULL, TRUE, "fsgame.ltx");
        const bool ltx = read_game_config();
        const bool worker = check_worker();
        const bool codecs = check_codecs();
        bool ok = ltx && worker && codecs;
        if (cycle == 1) {
            const bool memory = reference_cpu || check_memory_ready();
            const bool cpu = check_cpu();
            ok = ok && memory && cpu;
        }
        Core._destroy();
        xr_cpu_tasks::Task after_stop;
        const bool stopped = xr_cpu_tasks::WorkerCount() == 0 &&
            !xr_cpu_tasks::Submit(after_stop, empty_task, NULL);
        printf("core cycle=%u config=%d stopped=%d ok=%d\n", cycle, ltx, stopped, ok);
        if (!ok || !stopped)
            return 2;
    }
    return 0;
}
