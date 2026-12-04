#pragma once

namespace sound_voice_prefill
{
const unsigned MaxEncodedBytes = 512 * 1024;

// The sound owner reads the asset. Submit takes its own bounded copy.
// The source identity is an opaque key; callbacks never dereference it.
bool CanQueue(const void* source);
bool Submit(const void* source, const void* encoded, unsigned encodedBytes,
    unsigned pcmBytes, unsigned lineBytes, bool halfRate);

// A miss always allows the original decoder to serve this cache line.
bool CopyLine(const void* source, unsigned line, void* dest, unsigned lineBytes);
// A hit in the ordinary sound cache still advances the worker's read-ahead.
void Advance(const void* source, unsigned line, unsigned lineBytes);
void Forget(const void* source);
// Called only at a sound/level lifetime boundary. Joins the remaining callbacks.
void Clear();
}
