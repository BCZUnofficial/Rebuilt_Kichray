#include <windows.h>
#include <cstdio>

#if !defined(_M_X64) || !defined(_WIN64) || !defined(_MT) || !defined(_DLL) || defined(_DEBUG)
#error RuntimePlatformCheck requires AMD64 and the release DLL runtime (/MD).
#endif

static_assert(sizeof(void*) == 8, "Expected 64-bit pointers");
static_assert(sizeof(long) == 4, "Expected Windows LLP64");

int main()
{
    LARGE_INTEGER frequency;
    if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0)
        return 1;

    std::printf("AMD64 /MD, pointer=%zu, long=%zu, QPC=%lld Hz\n",
        sizeof(void*), sizeof(long), frequency.QuadPart);
    return 0;
}
