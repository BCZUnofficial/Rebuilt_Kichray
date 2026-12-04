#pragma once
#include <d3dcompiler.h>
#include <cstddef>
#include <string>

namespace native_shader_cache
{
// The cache owns its optional allocations in one unwind-enabled translation
// unit. The ordinary compiler and the engine VFS keep their original policy.
struct Session;

// One synchronous render-owner operation. Outside this scope every dependency
// is revalidated normally. A scope owns only hashes and provenance, never HLSL.
struct FileRevision {
    unsigned archive, offset, crc, bytes, packedBytes, modified;
};
using ResolveRevision = bool (*)(const char* path, const char* watchedRoot, FileRevision&);
struct ValidationStats {
    unsigned checks = 0, reused = 0, metadataOpens = 0;
    unsigned long long bytesHashed = 0, ticks = 0;
};
class ValidationBatch {
public:
    ValidationBatch(const char* root, ResolveRevision resolve, bool metrics);
    ~ValidationBatch();
    ValidationStats Stats() const;
    ValidationBatch(const ValidationBatch&) = delete;
    ValidationBatch& operator=(const ValidationBatch&) = delete;
private:
    struct State;
    State* previous_;
    static thread_local State* active_;
    friend bool ValidateDependency(const std::string&, const std::string&, bool (*)(const char*, const char*));
    friend bool Matches(const void*, std::size_t, const char*);
};

enum class Lookup { Miss, Stale, Corrupt, Hit };
Session* Begin(const char* root,const void* source,std::size_t size,const char* family,
    const char* name,const D3D_SHADER_MACRO* macros,const char* entry,const char* target,UINT flags);
void End(Session*);
const char* Key(const Session*);
void DisableStore(Session*);
void Observe(Session*,const char* path,bool present,const void* bytes,std::size_t size);
bool Matches(const void* bytes,std::size_t size,const char* digest);
using Validate = bool (*)(const char* path,const char* digest);
Lookup Read(Session*,Validate,ID3DBlob** out);
bool Write(Session*,ID3DBlob*);
}
