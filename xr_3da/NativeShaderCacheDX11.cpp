#include "NativeShaderCacheDX11.h"
#include "../xrCore/xrDiskCache.h"
#include <d3dcompiler.h>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace native_shader_cache
{
using Bytes = std::vector<unsigned char>;
using Dependencies = std::map<std::string, std::string>;
static const char Format[] = "XRDXBC01";
static const size_t MaxRecord = 32u * 1024u * 1024u;
static const unsigned MaxDependencies = 4096;

inline std::string CompilerIdentity()
{
    // The import library uses D3DCOMPILER_DLL_A. Taking &D3DCompile here can
    // yield a thunk in xrRender_R4 instead of the implementation in the DLL.
    HMODULE imported = GetModuleHandleA(D3DCOMPILER_DLL_A);
    FARPROC entry = imported ? GetProcAddress(imported, "D3DCompile") : nullptr;
    HMODULE implementation = nullptr;
    if (!entry || !GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(entry), &implementation))
        return {};
    char path[MAX_PATH];
    const DWORD count = GetModuleFileNameA(implementation, path, MAX_PATH);
    return count && count < MAX_PATH ? xr_disk_cache::FileDigest(path) : std::string();
}

inline bool AddField(xr_disk_cache::Hash& hash, const void* data, size_t size)
{
    const std::uint64_t length = size;
    return hash.Add(&length, sizeof(length)) && (!size || hash.Add(data, size));
}

inline bool AddString(xr_disk_cache::Hash& hash, const char* text)
{
    const unsigned char present = text != nullptr;
    return hash.Add(&present, 1) && (!present || AddField(hash, text, std::strlen(text)));
}

inline std::string RequestKey(const void* source, size_t source_size, const char* family,
    const char* name, const D3D_SHADER_MACRO* macros, const char* entry, const char* target, UINT flags)
{
    static const std::string compiler = CompilerIdentity();
    if (compiler.size() != 64) return {};
    // FXC resolves a relative source name against the process directory for
    // __FILE__ and debug metadata, even though include bytes come from our VFS.
    wchar_t directory[MAX_PATH];
    const DWORD length=GetCurrentDirectoryW(MAX_PATH,directory);
    if (!length || length>=MAX_PATH) return {};
    xr_disk_cache::Hash hash;
    if (!AddString(hash, Format) || !AddField(hash, compiler.data(), compiler.size()) ||
        !AddField(hash, directory, length*sizeof(directory[0])) ||
        !AddString(hash, family) || !AddString(hash, name) || !AddField(hash, source, source_size) ||
        !AddString(hash, entry) || !AddString(hash, target) || !hash.Add(&flags, sizeof(flags))) return {};
    if (macros) for (; macros->Name; ++macros)
        if (!AddString(hash, macros->Name) || !AddString(hash, macros->Definition)) return {};
    return hash.Finish();
}

inline void Append(Bytes& bytes, const void* data, size_t count)
{
    if (count) {
        const unsigned char* first = static_cast<const unsigned char*>(data);
        bytes.insert(bytes.end(), first, first + count);
    }
}

inline void AppendU32(Bytes& bytes, std::uint32_t value) { Append(bytes, &value, sizeof(value)); }
inline std::uint32_t ReadU32(const unsigned char* at)
{
    std::uint32_t value;
    std::memcpy(&value, at, sizeof(value));
    return value;
}

// Verify the DXBC chunk directory before returning any bytes to the renderer.
inline bool IsDXBC(const unsigned char* p, size_t size)
{
    if (size < 36 || std::memcmp(p, "DXBC", 4) || ReadU32(p + 24) != size) return false;
    const unsigned chunks = ReadU32(p + 28);
    if (chunks == 0 || chunks > (size - 32) / 4) return false;
    bool has_shader = false;
    for (unsigned i = 0; i < chunks; ++i) {
        const size_t pos = ReadU32(p + 32 + 4*i);
        if (pos < 32 + 4*chunks || pos > size - 8 || ReadU32(p + pos + 4) > size - pos - 8) return false;
        if (!std::memcmp(p + pos, "SHDR", 4) || !std::memcmp(p + pos, "SHEX", 4)) has_shader = true;
    }
    return has_shader;
}

inline bool Save(const char* path, const std::string& key, const Dependencies& includes, ID3DBlob* blob)
{
    const size_t code_size = blob->GetBufferSize();
    if (code_size > MaxRecord || includes.size() > MaxDependencies) return false;
    Bytes bytes;
    Append(bytes, Format, 8);
    bytes.resize(72); // 64 ASCII hex bytes for the SHA-256 of the rest of the record.
    Append(bytes, key.data(), key.size());
    AppendU32(bytes, static_cast<std::uint32_t>(includes.size()));
    for (const auto& dep : includes) {
        AppendU32(bytes, static_cast<std::uint32_t>(dep.first.size()));
        Append(bytes, dep.first.data(), dep.first.size());
        bytes.push_back(static_cast<unsigned char>(dep.second.size()));
        Append(bytes, dep.second.data(), dep.second.size());
    }
    if (bytes.size() > MaxRecord - code_size) return false;
    Append(bytes, blob->GetBufferPointer(), code_size);
    const std::string digest = xr_disk_cache::Digest(bytes.data()+72, bytes.size()-72);
    if (digest.size() != 64) return false;
    std::memcpy(bytes.data()+8, digest.data(), 64);
    return xr_disk_cache::Publish(path, bytes.data(), bytes.size());
}

// Records must address the same family or the explicit shared namespace.
// Resolver paths in a published record are already slash-normalized.
static bool AllowedPath(const std::string& path,const std::string& family_prefix)
{
    size_t at=0;
    if(path.compare(0,family_prefix.size(),family_prefix)==0)at=family_prefix.size();
    else if(path.compare(0,10,"r4/shared/")==0)at=10;
    else return false;
    if(at==path.size() || path.find_first_of(":\\\\")!=std::string::npos ||
        path.find('\0')!=std::string::npos)return false;
    while(at<path.size()) {
        const size_t slash=path.find('/',at);
        const size_t end=slash==std::string::npos ? path.size() : slash;
        if(end==at || path[end-1]=='.' || path[end-1]==' ')return false;
        if(slash==std::string::npos)return true;
        at=slash+1;
    }
    return false;
}

struct ValidationBatch::State {
    struct Entry { FileRevision revision; std::string hash; };
    std::map<std::string, Entry> files;
    std::string root;
    ResolveRevision resolve;
    bool metrics;
    ValidationStats stats;
    HANDLE changes;

    State(const char* path, ResolveRevision getRevision, bool measure)
        : root(path), resolve(getRevision), metrics(measure), changes(INVALID_HANDLE_VALUE) {
        // Watch the parent as well: replacing the r4 directory changes its
        // directory entry in the parent, not the contents of the old handle.
        char parent[MAX_PATH];
        char* leaf = nullptr;
        const DWORD length = GetFullPathNameA(path, MAX_PATH, parent, &leaf);
        if (resolve && length && length < MAX_PATH && leaf && parent[1] == ':') {
            *leaf = 0;
            const char drive[4] = {parent[0], parent[1], parent[2], 0};
            if (GetDriveTypeA(drive) == DRIVE_FIXED)
                changes = FindFirstChangeNotificationA(parent, TRUE,
                    FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                    FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_ATTRIBUTES);
        }
    }
    ~State() { if (changes != INVALID_HANDLE_VALUE) FindCloseChangeNotification(changes); }

    bool HasWatchedName(const std::string& path) {
        // A write via another hard link or a junction target can take place
        // outside the watched tree. Only memoize ordinary local filenames.
        char name[MAX_PATH], absolute[MAX_PATH], resolved[MAX_PATH + 4];
        if (_snprintf_s(name, _TRUNCATE, "%s/%s", root.c_str(), path.c_str() + 3) < 0) return false;
        const DWORD length = GetFullPathNameA(name, MAX_PATH, absolute, nullptr);
        if (!length || length >= MAX_PATH) return false;
        if (absolute[1] != ':') return false;
        if (metrics) ++stats.metadataOpens;
        HANDLE file = CreateFileA(absolute, FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        BY_HANDLE_FILE_INFORMATION info;
        const bool unique = GetFileInformationByHandle(file, &info) && info.nNumberOfLinks == 1;
        const DWORD n = unique ? GetFinalPathNameByHandleA(file, resolved, sizeof(resolved), 0) : 0;
        CloseHandle(file);
        return n == length + 4 && n < sizeof(resolved) && !_stricmp(resolved + 4, absolute);
    }

    bool Check(const std::string& path, const std::string& hash, Validate validate) {
        // Missing family-root probes participate in include precedence. Recheck
        // every one, even when a lower-priority parent-relative file was cached.
        FileRevision revision = {};
        if (hash.empty() || !resolve || !resolve(path.c_str(), root.c_str(), revision))
            return validate(path.c_str(), hash.c_str());
        // Mounted .db files are opened with FILE_SHARE_WRITE and their indexed
        // CRC/offset need not change after a write. Always hash their live data.
        // A loose edit or unavailable directory watch also restores full validation.
        if (revision.archive != ~0u || changes == INVALID_HANDLE_VALUE ||
            WaitForSingleObject(changes, 0) != WAIT_TIMEOUT)
            return validate(path.c_str(), hash.c_str());
        const auto found = files.find(path);
        if (found != files.end() && found->second.hash == hash &&
            std::memcmp(&found->second.revision, &revision, sizeof(revision)) == 0) {
            if (metrics) ++stats.reused;
            return true;
        }
        if (!validate(path.c_str(), hash.c_str())) {
            if (found != files.end()) files.erase(found);
            return false;
        }
        if ((found != files.end() || files.size() < MaxDependencies) && HasWatchedName(path)) {
            try { files[path] = Entry{revision, hash}; }
            catch (const std::bad_alloc&) { /* Optional memo; the SHA check above succeeded. */ }
        }
        return true;
    }
};
thread_local ValidationBatch::State* ValidationBatch::active_ = nullptr;
ValidationBatch::ValidationBatch(const char* root, ResolveRevision resolve, bool metrics)
    : previous_(active_) {
    active_ = nullptr;
    if (root && (resolve || metrics)) {
        try { active_ = new State(root, resolve, metrics); }
        catch (const std::bad_alloc&) {}
    }
}
ValidationBatch::~ValidationBatch() {
    delete active_;
    active_ = previous_;
}
ValidationStats ValidationBatch::Stats() const {
    return active_ ? active_->stats : ValidationStats();
}
bool ValidateDependency(const std::string& path, const std::string& hash, Validate validate) {
    auto* batch = ValidationBatch::active_;
    if (!batch) return validate(path.c_str(), hash.c_str());
    if (!batch->metrics) return batch->Check(path, hash, validate);
    LARGE_INTEGER start, end;
    QueryPerformanceCounter(&start);
    const bool valid = batch->Check(path, hash, validate);
    QueryPerformanceCounter(&end);
    ++batch->stats.checks;
    batch->stats.ticks += end.QuadPart - start.QuadPart;
    return valid;
}

static Lookup Load(const char* path, const std::string& key, const std::string& family_prefix,
    Validate validate, ID3DBlob** out)
{
    Bytes bytes;
    if (!xr_disk_cache::Read(path, MaxRecord, bytes)) return Lookup::Miss;
    if (bytes.size() < 140 || std::memcmp(bytes.data(),Format,8) ||
        std::memcmp(bytes.data()+72,key.data(),64)) return Lookup::Corrupt;
    const auto digest = xr_disk_cache::Digest(bytes.data()+72, bytes.size()-72);
    if (digest.size()!=64 || std::memcmp(bytes.data()+8,digest.data(),64)) return Lookup::Corrupt;
    const unsigned count = ReadU32(bytes.data()+136);
    if (count > MaxDependencies) return Lookup::Corrupt;
    size_t cursor = 140;
    for (unsigned i = 0; i < count; ++i) {
        if (bytes.size() - cursor < 4) return Lookup::Corrupt;
        const unsigned len = ReadU32(bytes.data()+cursor);
        cursor += 4;
        if (!len || len >= MAX_PATH || bytes.size()-cursor <= len) return Lookup::Corrupt;
        const std::string name(reinterpret_cast<const char*>(bytes.data()+cursor), len);
        cursor += len;
        const unsigned n = bytes[cursor++];
        if ((n != 0 && n != 64) || bytes.size()-cursor < n) return Lookup::Corrupt;
        const std::string hash(reinterpret_cast<const char*>(bytes.data()+cursor), n);
        cursor += n;
        if (!AllowedPath(name,family_prefix) || hash.find('\0')!=std::string::npos) return Lookup::Corrupt;
        if (!ValidateDependency(name, hash, validate)) return Lookup::Stale;
    }
    const size_t size = bytes.size()-cursor;
    if (!IsDXBC(bytes.data()+cursor, size)) return Lookup::Corrupt;
    if (FAILED(D3DCreateBlob(size, out))) return Lookup::Miss;
    std::memcpy((*out)->GetBufferPointer(), bytes.data()+cursor, size);
    return Lookup::Hit;
}

struct Session
{
    std::string key,path,family_prefix;
    Dependencies dependencies;
    bool recordable = true;
};

Session* Begin(const char* root,const void* source,size_t size,const char* family,const char* name,
    const D3D_SHADER_MACRO* macros,const char* entry,const char* target,UINT flags)
{
    if(!root || !*root)return nullptr;
    try {
        std::unique_ptr<Session> session(new Session);
        session->key=RequestKey(source,size,family,name,macros,entry,target,flags);
        if(session->key.size()!=64)return nullptr;
        session->path=root;
        if(session->path.back()!='\\' && session->path.back()!='/')session->path+='\\';
        session->path+="cache\\r4_shaders\\"+session->key+".dxbc";
        if(session->path.size()>=MAX_PATH)return nullptr;
        session->family_prefix=std::string("r4/")+family+"/";
        return session.release();
    } catch(const std::bad_alloc&) {return nullptr;}
}

void End(Session* session) {delete session;}
const char* Key(const Session* session) {return session ? session->key.c_str() : "-";}
void DisableStore(Session* session) {if(session)session->recordable=false;}

void Observe(Session* session,const char* path,bool present,const void* bytes,size_t size)
{
    if(!session || !session->recordable)return;
    try {
        const std::string value=present ? xr_disk_cache::Digest(bytes,size) : std::string();
        const auto saved=session->dependencies.emplace(path,value);
        if((present && value.empty()) || saved.first->second!=value || session->dependencies.size()>MaxDependencies)
            session->recordable=false;
    } catch(const std::bad_alloc&) {session->recordable=false;}
}

bool Matches(const void* bytes,size_t size,const char* digest)
{
    if(!*digest)return false;
    if (ValidationBatch::active_ && ValidationBatch::active_->metrics)
        ValidationBatch::active_->stats.bytesHashed += size;
    try {return xr_disk_cache::Digest(bytes,size)==digest;}
    catch(const std::bad_alloc&) {return false;}
}

Lookup Read(Session* session,Validate validate,ID3DBlob** out)
{
    try {return Load(session->path.c_str(),session->key,session->family_prefix,validate,out);}
    catch(const std::bad_alloc&) {session->recordable=false;return Lookup::Miss;}
}

bool Write(Session* session,ID3DBlob* blob)
{
    if(!session || !session->recordable || !blob)return false;
    try {return Save(session->path.c_str(),session->key,session->dependencies,blob);}
    catch(const std::bad_alloc&) {return false;}
}
}
