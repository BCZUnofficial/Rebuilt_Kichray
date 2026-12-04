#include "stdafx.h"
#pragma hdrstop

#include "SoundVoicePrefill.h"
#include "SoundRender.h"
#include "../xrCore/xrCpuTasks.h"
#include <atomic>
#include <cstdlib>
#include <mutex>

namespace sound_voice_prefill
{
namespace
{
const unsigned SlotCount = 8;
const unsigned MaxLines = 48;
const unsigned MaxPcmBytes = 192 * 1024;
const unsigned MaxLineBytes = 16 * 1024;

struct Input
{
    unsigned char* data = nullptr;
    unsigned size = 0;
    unsigned pos = 0;
};

size_t Read(void* dest, size_t size, size_t count, void* context)
{
    Input& input = *static_cast<Input*>(context);
    if (!size) return 0;
    const size_t available = (input.size - input.pos) / size;
    if (count > available) count = available;
    const unsigned bytes = unsigned(count * size);
    if (bytes) memcpy(dest, input.data + input.pos, bytes);
    input.pos += bytes;
    return count;
}

int Seek(void* context, ogg_int64_t offset, int whence)
{
    Input& input = *static_cast<Input*>(context);
    unsigned base = 0;
    switch (whence) {
    case SEEK_SET: break;
    case SEEK_CUR: base = input.pos; break;
    case SEEK_END: base = input.size; break;
    default: return -1;
    }
    if (offset < -ogg_int64_t(base) || offset > ogg_int64_t(input.size - base)) return -1;
    input.pos = unsigned(base + offset);
    return 0;
}

int Close(void*) { return 0; }
long Tell(void* context) { return long(static_cast<Input*>(context)->pos); }

struct Slot
{
    xr_cpu_tasks::Task task;
    const void* key = nullptr;
    unsigned long long lastUse = 0;
    Input input;
    OggVorbis_File vorbis = {};
    bool opened = false;
    bool halfRate = false;
    std::atomic<bool> stop{false};
    std::atomic<bool> failed{false};
    unsigned char* pcm = nullptr;
    unsigned pcmBytes = 0, lineBytes = 0, totalLines = 0;
    unsigned capacity = 0, chunk = 0;
    unsigned begin = 0, end = 0, windowStart = 0;
    // The owner invalidates the batch under the registry lock BEFORE dispatch.
    // The worker writes each cell once and publishes its absolute line number.
    std::atomic<unsigned> published[MaxLines];
    bool profile = false;
    LONGLONG submittedAt = 0, firstLineTicks = 0;
};

std::mutex registry;
Slot slots[SlotCount];
unsigned long long serial = 0;
struct Counters
{
    unsigned submitted = 0, refills = 0, hits = 0, misses = 0, failed = 0;
    unsigned firstLines = 0, peakBytes = 0;
    LONGLONG firstTicks = 0, slowestTicks = 0;
};
Counters counters;

LONGLONG Now()
{
    LARGE_INTEGER time;
    QueryPerformanceCounter(&time);
    return time.QuadPart;
}

unsigned LinesForBytes(unsigned bytes, unsigned lineBytes)
{
    return bytes / lineBytes + (bytes % lineBytes != 0);
}

short ToSample(float sample)
{
    const int value = iFloor(sample * 32768.f);
    return short(value > 32767 ? 32767 : value < -32768 ? -32768 : value);
}

bool DecodeLine(Slot& slot, unsigned line)
{
    const unsigned index = line % slot.capacity;
    unsigned char* bytes = slot.pcm + index * slot.lineBytes;
    const unsigned valid = _min(slot.lineBytes, slot.pcmBytes - line * slot.lineBytes);
    short* dest = reinterpret_cast<short*>(bytes);
    unsigned remaining = (valid / sizeof(short)) * (slot.halfRate ? 2 : 1);
    bool pending = false;
    float previous = 0.f;
    while (remaining) {
        float** pcm;
        int section;
        const long read = ov_read_float(&slot.vorbis, &pcm, int(remaining), &section);
        if (read <= 0 || unsigned(read) > remaining) return false;
        unsigned i = 0;
        if (slot.halfRate) {
            if (pending) *dest++ = ToSample((previous + pcm[0][i++]) * 0.5f);
            for (; i + 1 < unsigned(read); i += 2)
                *dest++ = ToSample((pcm[0][i] + pcm[0][i + 1]) * 0.5f);
            pending = i < unsigned(read);
            if (pending) previous = pcm[0][i];
        } else {
            for (; i < unsigned(read); ++i) *dest++ = ToSample(pcm[0][i]);
        }
        remaining -= unsigned(read);
    }
    if (valid < slot.lineBytes) memset(bytes + valid, 0, slot.lineBytes - valid);
    slot.published[index].store(line + 1, std::memory_order_release);
    return true;
}

bool Open(Slot& slot)
{
    const ov_callbacks callbacks = { Read, Seek, Close, Tell };
    if (ov_open_callbacks(&slot.input, &slot.vorbis, nullptr, 0, callbacks) != 0) return false;
    slot.opened = true;
    const vorbis_info* info = ov_info(&slot.vorbis, -1);
    if (ov_streams(&slot.vorbis) != 1 || !info || info->channels != 1 || info->rate != 44100)
        return false;
    const ogg_int64_t frames = ov_pcm_total(&slot.vorbis, -1);
    return frames >= 0 && frames / (slot.halfRate ? 2 : 1) == slot.pcmBytes / sizeof(short);
}

void __cdecl Decode(void* context)
{
    Slot& slot = *static_cast<Slot*>(context);
    if (slot.stop.load(std::memory_order_relaxed)) return;
    if (!slot.opened && !Open(slot)) {
        slot.failed.store(true, std::memory_order_relaxed);
        return;
    }
    const ogg_int64_t startFrame = ogg_int64_t(slot.begin) * slot.lineBytes / (slot.halfRate ? 1 : 2);
    if (ov_pcm_tell(&slot.vorbis) != startFrame && ov_pcm_seek(&slot.vorbis, startFrame) != 0) {
        slot.failed.store(true, std::memory_order_relaxed);
        return;
    }
    for (unsigned line = slot.begin; line < slot.end; ++line) {
        if (slot.stop.load(std::memory_order_relaxed)) return;
        if (!DecodeLine(slot, line)) {
            slot.failed.store(true, std::memory_order_relaxed);
            return;
        }
        if (slot.profile && !line && !slot.firstLineTicks) slot.firstLineTicks = Now() - slot.submittedAt;
    }
}

// Only called with the registry lock after the previous writer has retired.
bool Dispatch(Slot& slot, unsigned first, unsigned count)
{
    if (first != slot.end) slot.windowStart = first;
    slot.begin = first;
    slot.end = first + _min(count, slot.totalLines - first);
    if (slot.end > slot.capacity) slot.windowStart = _max(slot.windowStart, slot.end - slot.capacity);
    for (unsigned i = first; i < slot.end; ++i)
        slot.published[i % slot.capacity].store(0, std::memory_order_relaxed);
    if (xr_cpu_tasks::SubmitBackground(slot.task, Decode, &slot)) return true;
    slot.failed.store(true, std::memory_order_relaxed);
    return false;
}

Slot* Find(const void* key)
{
    for (Slot& slot : slots)
        if (slot.key == key) return &slot;
    return nullptr;
}

Slot* Reusable()
{
    Slot* oldest = nullptr;
    for (Slot& slot : slots) {
        if (!slot.pcm) return &slot;
        if (!xr_cpu_tasks::Ready(slot.task)) continue;
        if (!slot.key) return &slot;
        if (!oldest || slot.lastUse < oldest->lastUse) oldest = &slot;
    }
    return oldest;
}

void Release(Slot& slot)
{
    if (slot.profile) {
        if (slot.failed.load(std::memory_order_relaxed)) ++counters.failed;
        if (slot.firstLineTicks) {
            ++counters.firstLines;
            counters.firstTicks += slot.firstLineTicks;
            counters.slowestTicks = _max(counters.slowestTicks, slot.firstLineTicks);
        }
    }
    if (slot.opened) ov_clear(&slot.vorbis);
    std::free(slot.input.data);
    std::free(slot.pcm);
    slot.input = Input();
    slot.pcm = nullptr;
    slot.key = nullptr;
    slot.opened = false;
    slot.profile = false;
    slot.firstLineTicks = 0;
}
}

bool CanQueue(const void* source)
{
    if (!source || !xr_cpu_tasks::BackgroundAvailable()) return false;
    std::lock_guard<std::mutex> lock(registry);
    return !Find(source) && Reusable() != nullptr;
}

bool Submit(const void* source, const void* encoded, unsigned encodedBytes,
    unsigned pcmBytes, unsigned lineBytes, bool halfRate)
{
    if (!source || !encoded || !encodedBytes || encodedBytes > MaxEncodedBytes ||
        !pcmBytes || (pcmBytes & 1) || !lineBytes || (lineBytes & 1) || lineBytes > MaxLineBytes ||
        !xr_cpu_tasks::BackgroundAvailable()) return false;
    const unsigned rate = halfRate ? 22050 : 44100;
    const unsigned chunk = _min(8u, LinesForBytes(rate * 2 * sdef_target_block / 1000, lineBytes));
    const unsigned initial = _min(25u, LinesForBytes(rate * 2 * sdef_target_size / 1000, lineBytes));
    const unsigned total = LinesForBytes(pcmBytes, lineBytes);
    const unsigned capacity = _min(total, initial + 2 * chunk);
    if (capacity > MaxLines || capacity * lineBytes > MaxPcmBytes) return false;

    std::lock_guard<std::mutex> lock(registry);
    if (Find(source)) return false;
    Slot* slot = Reusable();
    if (!slot) return false;
    Release(*slot);
    slot->input.data = static_cast<unsigned char*>(std::malloc(encodedBytes));
    slot->pcm = static_cast<unsigned char*>(std::malloc(capacity * lineBytes));
    if (!slot->input.data || !slot->pcm) {
        Release(*slot);
        return false;
    }
    memcpy(slot->input.data, encoded, encodedBytes);
    slot->input.size = encodedBytes;
    slot->pcmBytes = pcmBytes;
    slot->lineBytes = lineBytes;
    slot->halfRate = halfRate;
    slot->capacity = capacity;
    slot->totalLines = total;
    slot->chunk = chunk;
    slot->end = slot->windowStart = 0;
    slot->stop.store(false, std::memory_order_relaxed);
    slot->failed.store(false, std::memory_order_relaxed);
    for (unsigned i = 0; i < capacity; ++i) slot->published[i].store(0, std::memory_order_relaxed);
    slot->key = source;
    slot->lastUse = ++serial;
    slot->profile = strstr(Core.Params, "-profile_voice") != nullptr;
    if (slot->profile) slot->submittedAt = Now();
    if (!Dispatch(*slot, 0, initial)) {
        Release(*slot);
        return false;
    }
    if (slot->profile) {
        ++counters.submitted;
        unsigned bytes = 0;
        for (const Slot& s : slots)
            if (s.pcm) bytes += s.input.size + s.capacity * s.lineBytes;
        counters.peakBytes = _max(counters.peakBytes, bytes);
    }
    return true;
}

static bool Consume(const void* source, unsigned line, void* dest, unsigned lineBytes)
{
    if (!source) return false;
    std::unique_lock<std::mutex> lock(registry, std::try_to_lock);
    if (!lock.owns_lock()) return false;
    Slot* slot = Find(source);
    if (!slot || line >= slot->totalLines || lineBytes != slot->lineBytes) return false;
    slot->lastUse = ++serial;
    const unsigned index = line % slot->capacity;
    const bool hit = slot->published[index].load(std::memory_order_acquire) == line + 1;
    if (dest && hit) memcpy(dest, slot->pcm + index * lineBytes, lineBytes);
    if (slot->profile && dest) {
        if (hit) ++counters.hits;
        else ++counters.misses;
    }
    const bool rewind = !hit && line < slot->windowStart;
    const bool nearEnd = slot->end < slot->totalLines && line + slot->chunk * 2 >= slot->end;
    if ((rewind || nearEnd) && !slot->failed.load(std::memory_order_relaxed) && xr_cpu_tasks::Ready(slot->task)) {
        // A seek or a starving reader can jump over the prepared window.
        // Decode from the new playback position, never all intervening bytes.
        const unsigned next = rewind ? line : _max(slot->end, line);
        if (Dispatch(*slot, next, rewind ? slot->chunk * 3 : slot->chunk) && slot->profile)
            ++counters.refills;
    }
    return hit;
}

bool CopyLine(const void* source, unsigned line, void* dest, unsigned lineBytes)
{
    return dest && Consume(source, line, dest, lineBytes);
}

void Advance(const void* source, unsigned line, unsigned lineBytes)
{
    Consume(source, line, nullptr, lineBytes);
}

void Forget(const void* source)
{
    if (!source) return;
    std::lock_guard<std::mutex> lock(registry);
    Slot* slot = Find(source);
    if (!slot) return;
    slot->key = nullptr;
    slot->stop.store(true, std::memory_order_relaxed);
    if (xr_cpu_tasks::Ready(slot->task)) Release(*slot);
}

void Clear()
{
    std::lock_guard<std::mutex> lock(registry);
    for (Slot& slot : slots) slot.stop.store(true, std::memory_order_relaxed);
    for (Slot& slot : slots) {
        if (!slot.pcm) continue;
        xr_cpu_tasks::Cancel(slot.task);
        Release(slot);
    }
    if (counters.submitted) {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        const double ms = 1000.0 / double(freq.QuadPart);
        Msg("* [voice_prefill] submitted=%u refills=%u ready_hits=%u fallback_lines=%u decode_failures=%u "
            "first_ready_count=%u first_ready_avg_ms=%.3f first_ready_max_ms=%.3f peak_payload_bytes=%u",
            counters.submitted, counters.refills, counters.hits, counters.misses, counters.failed,
            counters.firstLines, counters.firstLines ? counters.firstTicks * ms / counters.firstLines : 0.0,
            counters.slowestTicks * ms, counters.peakBytes);
        counters = Counters();
    }
}
}
