#include "cpu_check.h"
#include "../../xrCore/xrCore.h"
#include "../../xrCore/xrCpuTasks.h"
#include <intrin.h>
#include <xmmintrin.h>

#define ENGINE_API __declspec(dllimport)
#include "../../xr_3da/xrCPU_Pipe.h"
#include "../../xr_3da/SkinningTypes.h"

namespace {
bool fail(int line)
{
    fprintf(stderr, "CPU check failed at line %d\n", line);
    return false;
}

struct Results
{
    FILE* stream;
    unsigned count = 0;
    unsigned hash = 2166136261u;
    explicit Results(FILE* file) : stream(file) {}
    void add(const void* src, size_t bytes)
    {
        const unsigned char* data = static_cast<const unsigned char*>(src);
        fwrite(data, 1, bytes, stream);
        for (size_t i = 0; i != bytes; ++i)
            hash = (hash ^ data[i]) * 16777619u;
        ++count;
    }
    void print(const char* name) const
    {
        printf("CPU_RESULT %s %u %08x\n", name, count, hash);
    }
};

struct ThreadState { DWORD id; unsigned state; };
void capture_fp(void* arg)
{
    ThreadState& result = *static_cast<ThreadState*>(arg);
    result.id = GetCurrentThreadId();
    result.state = _mm_getcsr() & 0xffc0;
    _MM_SET_ROUNDING_MODE(_MM_ROUND_DOWN);
}

bool check_environment()
{
    int regs[4];
    __cpuid(regs, 0);
    char vendor[13] = {};
    memcpy(vendor, &regs[1], 4);
    memcpy(vendor + 4, &regs[3], 4);
    memcpy(vendor + 8, &regs[2], 4);
    __cpuid(regs, 1);
    const unsigned version = regs[0];
    if (strcmp(vendor, CPU::ID.v_name) || (version & 15) != unsigned(CPU::ID.stepping))
        return fail(__LINE__);
#ifdef _M_X64
    const unsigned family = (version >> 8) & 15;
    const unsigned model = ((version >> 4) & 15) | ((family == 6 || family == 15) ? (version >> 12) & 0xf0 : 0);
    if (unsigned(CPU::ID.model) != model || unsigned(CPU::ID.family) != family + (family == 15 ? (version >> 20) & 255 : 0))
        return fail(__LINE__);
    __cpuid(regs, int(0x80000000u));
    if (unsigned(regs[0]) >= 0x80000004u) {
        char brand[49] = {};
        for (int i = 0; i != 3; ++i) {
            __cpuid(regs, int(0x80000002u + i));
            memcpy(brand + i * 16, regs, 16);
        }
        if (strcmp(brand + strspn(brand, " "), CPU::ID.model_name)) return fail(__LINE__);
    }
    FPU::m53();
    if (_MM_GET_ROUNDING_MODE() != _MM_ROUND_TOWARD_ZERO) return fail(__LINE__);
    FPU::m24r();
#endif
    const unsigned normal = _mm_getcsr() & 0xffc0;
    if ((normal & _MM_ROUND_MASK) != _MM_ROUND_NEAREST || !(normal & _MM_FLUSH_ZERO_ON)) return fail(__LINE__);
    LARGE_INTEGER hz;
    if (!QueryPerformanceFrequency(&hz) || CPU::qpc_freq != u64(hz.QuadPart) || CPU::clk_per_second == 0) return fail(__LINE__);
    const u64 qpc = CPU::QPC();
    const u64 tsc = CPU::GetCLK();
    Sleep(2);
    if (CPU::QPC() <= qpc || CPU::GetCLK() <= tsc) return fail(__LINE__);
    xr_cpu_tasks::Task ticket;
    ThreadState worker = {};
    for (unsigned attempt = 0; attempt != 2; ++attempt) {
        if (!xr_cpu_tasks::SubmitBackground(ticket, capture_fp, &worker)) return fail(__LINE__);
        xr_cpu_tasks::Wait(ticket);
        if (worker.id == GetCurrentThreadId() || worker.state != normal || (_mm_getcsr() & 0xffc0) != normal) return fail(__LINE__);
    }
    printf("CPU_ENV vendor=%s model=%s F%d/M%d/S%d features=%x os=%x qpc=%llu tsc=%llu main_mxcsr=%x worker_mxcsr=%x\n",
        vendor, CPU::ID.model_name, CPU::ID.family, CPU::ID.model, CPU::ID.stepping,
        CPU::ID.feature, CPU::ID.os_support, CPU::qpc_freq, CPU::clk_per_second, normal, worker.state);
    return true;
}

bool check_buffers(const xrDispatchTable& table, Results& copied, Results& filled)
{
    alignas(16) static unsigned char source[260 * 1024 + 128], dest[sizeof(source)];
    for (size_t i = 0; i < sizeof(source); ++i) source[i] = static_cast<unsigned char>(i * 13 + 19);
    const unsigned counts[] = {0, 1, 3, 4, 7, 8, 15, 16, 31, 63, 64, 65, 4095, 65536, 260 * 1024};
    for (unsigned offset : {0u, 1u, 3u, 7u}) {
        for (unsigned n : counts) {
            memset(dest, 0xcd, n + 32);
            unsigned char* start = dest + 8 + offset;
            table.memCopy(start, source + 3, n);
            if (start[-1] != 0xcd || start[n] != 0xcd || memcmp(start, source + 3, n)) return fail(__LINE__);
            copied.add(start, n);
        }
    }
    alignas(16) unsigned words[1032];
    for (unsigned offset : {1u, 2u}) {
        for (unsigned n : {0u, 1u, 2u, 7u, 15u, 16u, 17u, 1024u}) {
            for (unsigned value : {0u, 0x0180ffa5u, 0xfedcba98u}) {
                std::fill_n(words, n + 4, 0xccccccccu);
                table.memFill32(words + offset, n, value);
                if (words[offset - 1] != 0xccccccccu || words[offset + n] != 0xccccccccu) return fail(__LINE__);
                for (unsigned i = 0; i != n; ++i) if (words[offset + i] != value) return fail(__LINE__);
                filled.add(words + offset, n * sizeof(u32));
            }
        }
    }
    return true;
}

bool check_geometry(const xrDispatchTable& table, FILE* stream)
{
    Fmatrix world, local;
    world.identity(); world._11 = 0; world._12 = 1; world._21 = -1; world._22 = 0; world._41 = 4;
    local.identity(); local._41 = 2; local._42 = 3; local._43 = 1;
    CBoneInstance bones[2] = {};
    bones[0].mRenderTransform = world;
    table.m44_mul(&bones[1].mRenderTransform, &world, &local);
    if (bones[1].mRenderTransform._41 != 1 || bones[1].mRenderTransform._42 != 2 || bones[1].mRenderTransform._43 != 1)
        return fail(__LINE__);
    vertBoned1W one[17] = {};
    vertBoned2W two[17] = {};
    vertRender out[18] = {};
    Results skinned1(stream), skinned2(stream), transferred(stream), matrices(stream);
    for (unsigned i = 0; i < 17; ++i) {
        one[i].P.set(float(i), 4, -2); one[i].N.set(0, 1, 0);
        one[i].u = float(i) / 8; one[i].v = -.25f; one[i].matrix = i % 2;
        two[i].P = one[i].P; two[i].N = one[i].N; two[i].u = one[i].u; two[i].v = one[i].v;
        two[i].matrix0 = 0; two[i].matrix1 = i % 2; two[i].w = float(i % 5) / 4;
    }
    for (unsigned n : {0u, 1u, 7u, 8u, 9u, 16u, 17u}) {
        for (unsigned weights : {1u, 2u}) {
            memset(out, 0xcd, sizeof(out));
            if (weights == 1) table.skin1W(out, one, n, bones);
            else table.skin2W(out, two, n, bones);
            for (unsigned i = 0; i != n; ++i) {
                float fraction = i % 2 ? (weights == 1 ? 1.f : two[i].w) : 0.f;
                vertRender expected;
                expected.P.set(-3 * fraction, float(i) + 2 * fraction, -2 + fraction);
                expected.N.set(-1, 0, 0); expected.u = one[i].u; expected.v = one[i].v;
                if (out[i].P.x != expected.P.x || out[i].P.y != expected.P.y || out[i].P.z != expected.P.z ||
                    out[i].N.x != expected.N.x || out[i].N.y != expected.N.y || out[i].N.z != expected.N.z ||
                    out[i].u != expected.u || out[i].v != expected.v) return fail(__LINE__);
            }
            if (reinterpret_cast<const unsigned char*>(&out[n])[0] != 0xcd) return fail(__LINE__);
            (weights == 1 ? skinned1 : skinned2).add(out, n * sizeof(out[0]));
        }
    }
    for (unsigned stride : {24u, 28u, 32u, 40u}) {
        alignas(16) unsigned char src[120] = {}, dst[124];
        for (unsigned i = 0; i != 3; ++i) {
            float pn[] = {float(i), 4, -2, 0, 1, 0};
            memcpy(src + i * stride, pn, sizeof(pn));
            memset(src + i * stride + 24, 31 + i, stride - 24);
        }
        for (unsigned transform : {0u, 1u}) {
            u16 srcIndices[6] = {0, 4, 2, 6, 8, 10};
            for (unsigned n : {0u, 5u, 6u}) {
                u16 indices[7] = {0,0,0,0,0,0,0};
                memset(dst, 0xcd, sizeof(dst));
                table.transfer(dst, src, 3, stride, indices, srcIndices, n, 32, transform ? &world : nullptr);
                if (dst[3 * stride] != 0xcd || indices[n] != 0) return fail(__LINE__);
                for (unsigned i = 0; i < n; ++i) if (indices[i] != srcIndices[i] + 32) return fail(__LINE__);
                for (unsigned i = 0; i < 3; ++i) {
                    if (transform) {
                        const float pn[] = {0, float(i), -2, -1, 0, 0};
                        if (memcmp(dst + stride*i, pn, sizeof(pn)) || memcmp(dst + stride*i+24, src + stride*i+24, stride-24)) return fail(__LINE__);
                    } else if (memcmp(dst + stride*i, src + stride*i, stride)) return fail(__LINE__);
                }
                transferred.add(dst, 3*stride); transferred.add(indices, n*sizeof(u16));
            }
        }
    }
    u32 random = 0x17193321;
    auto sample = [&random]() {
        random = 1664525u * random + 1013904223u;
        const u32 bits = (random & 0x807fffffu) | (127u + ((random >> 24) & 3u)) << 23;
        float result;
        memcpy(&result, &bits, sizeof(result));
        return result;
    };
    for (unsigned trial = 0; trial != 128; ++trial) {
        Fmatrix a, b, d;
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) { a.m[i][j] = sample(); b.m[i][j] = sample(); }
        table.m44_mul(&d, &a, &b);
        for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) {
            double exact = 0;
            for (int k = 0; k < 4; ++k) exact += double(a.m[k][j]) * b.m[i][k];
            if (!(fabs(exact - d.m[i][j]) < 0.00015)) return fail(__LINE__);
        }
        matrices.add(&d, sizeof(d));
    }
    skinned1.print("skin1W"); skinned2.print("skin2W"); transferred.print("transfer"); matrices.print("m44");
    return true;
}
}

bool check_cpu()
{
    if (!check_environment()) return fail(__LINE__);
    HMODULE pipe = LoadLibraryA("xrCPU_Pipe.dll");
    if (!pipe) return fail(__LINE__);
    char modulePath[MAX_PATH] = {};
    if (GetModuleFileNameA(pipe, modulePath, MAX_PATH)) printf("CPU_MODULE %s\n", modulePath);
    xrBinder* bind = reinterpret_cast<xrBinder*>(GetProcAddress(pipe, "xrBind_PSGP"));
    bool ok = bind != nullptr;
    FILE* stream = nullptr;
    if (fopen_s(&stream, "cpu-results.bin", "wb")) {
        FreeLibrary(pipe);
        return fail(__LINE__);
    }
    Results copied(stream), filled(stream);
    xrDispatchTable table = {};
    if (ok) {
        for (u32 features : {0u, u32(CPU::ID.feature & CPU::ID.os_support)}) {
            bind(&table, features);
            ok = table.memCopy && !table.memFill && table.memFill32 && table.m44_mul && table.skin1W && table.skin2W && table.transfer;
            if (!ok || !(ok = check_buffers(table, copied, filled))) break;
        }
        if (ok) ok = check_geometry(table, stream);
    }
    if (ok) { copied.print("copy"); filled.print("fill32"); }
    if (ferror(stream)) ok = false;
    if (fclose(stream) != 0) ok = false;
    FreeLibrary(pipe);
    return ok;
}
