#pragma once
#include <windows.h>
#include <wincrypt.h>
#include <cstdio>
#include <string>
#include <vector>

#pragma comment(lib, "advapi32.lib")

namespace xr_disk_cache
{
namespace detail
{
class Algorithm
{
public:
    HCRYPTPROV handle;
    Algorithm() : handle(0)
    {
        if (!CryptAcquireContextA(&handle, nullptr, MS_ENH_RSA_AES_PROV_A, PROV_RSA_AES,
            CRYPT_VERIFYCONTEXT | CRYPT_SILENT)) handle = 0;
    }
    ~Algorithm() { if (handle) CryptReleaseContext(handle, 0); }
};

inline HCRYPTPROV SHA256Algorithm()
{
    static Algorithm provider;
    return provider.handle;
}

class File
{
    HANDLE handle;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
public:
    explicit File(HANDLE h) : handle(h) {}
    ~File() { Close(); }
    HANDLE Get() const { return handle; }
    bool Valid() const { return handle != INVALID_HANDLE_VALUE; }
    bool Close()
    {
        if (!Valid()) return true;
        const HANDLE h = handle;
        handle = INVALID_HANDLE_VALUE;
        return CloseHandle(h) != FALSE;
    }
};

inline bool EnsureDirectory(const std::string& dir)
{
    const DWORD attr = GetFileAttributesA(dir.c_str());
    if (attr != INVALID_FILE_ATTRIBUTES) return (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (CreateDirectoryA(dir.c_str(), nullptr)) return true;
    const DWORD error = GetLastError();
    if (error == ERROR_PATH_NOT_FOUND) {
        const size_t sep = dir.find_last_of("\\/");
        if (sep == std::string::npos || !sep || !EnsureDirectory(dir.substr(0, sep))) return false;
        if (CreateDirectoryA(dir.c_str(), nullptr)) return true;
    }
    if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
    const DWORD created = GetFileAttributesA(dir.c_str());
    return created != INVALID_FILE_ATTRIBUTES && (created & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

inline HANDLE OpenRead(const char* path)
{
    return CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
}
}

class Hash
{
    HCRYPTHASH handle;
    bool valid;
    Hash(const Hash&) = delete;
    Hash& operator=(const Hash&) = delete;
public:
    Hash() : handle(0), valid(false)
    {
        auto algorithm = detail::SHA256Algorithm();
        // The engine's XP target hides CALG_SHA_256 in recent SDK headers.
        // Use its published CryptoAPI ID; unsupported providers simply decline.
        const ALG_ID sha256 = ALG_CLASS_HASH | ALG_TYPE_ANY | 12u;
        if (algorithm) valid = CryptCreateHash(algorithm, sha256, 0, 0, &handle) != FALSE;
    }
    ~Hash() { if (handle) CryptDestroyHash(handle); }
    bool Add(const void* data, size_t bytes)
    {
        if (!valid || (!data && bytes)) return valid = false;
        const auto* p = static_cast<const unsigned char*>(data);
        while (bytes) {
            const ULONG n = bytes > 0x40000000u ? 0x40000000u : static_cast<ULONG>(bytes);
            if (!CryptHashData(handle, p, n, 0)) return valid = false;
            p += n;
            bytes -= n;
        }
        return true;
    }
    std::string Finish()
    {
        if (!valid) return {};
        valid = false;
        unsigned char digest[32];
        DWORD size = sizeof(digest);
        if (!CryptGetHashParam(handle, HP_HASHVAL, digest, &size, 0) || size != sizeof(digest)) return {};
        static const char digits[] = "0123456789abcdef";
        std::string hex(sizeof(digest) * 2, '0');
        for (size_t i = 0; i < sizeof(digest); ++i) {
            hex[2*i] = digits[digest[i] >> 4];
            hex[2*i+1] = digits[digest[i] & 15];
        }
        return hex;
    }
};

inline std::string Digest(const void* data, size_t bytes)
{
    Hash hash;
    hash.Add(data, bytes);
    return hash.Finish();
}

inline std::string FileDigest(const char* path)
{
    detail::File file(detail::OpenRead(path));
    if (!file.Valid()) return {};
    Hash hash;
    unsigned char buffer[16384];
    for (;;) {
        DWORD n;
        if (!ReadFile(file.Get(), buffer, sizeof(buffer), &n, nullptr)) return {};
        if (!n) return hash.Finish();
        if (!hash.Add(buffer, n)) return {};
    }
}

inline bool Read(const char* path, size_t limit, std::vector<unsigned char>& out)
{
    out.clear();
    detail::File file(detail::OpenRead(path));
    LARGE_INTEGER length;
    if (!file.Valid() || !GetFileSizeEx(file.Get(), &length) || length.QuadPart < 0 ||
        static_cast<unsigned long long>(length.QuadPart) > limit ||
        static_cast<unsigned long long>(length.QuadPart) > out.max_size()) return false;
    out.resize(static_cast<size_t>(length.QuadPart));
    size_t offset = 0;
    while (offset < out.size()) {
        const size_t left = out.size() - offset;
        const DWORD chunk = static_cast<DWORD>(left > 0x100000u ? 0x100000u : left);
        DWORD read;
        if (!ReadFile(file.Get(), out.data()+offset, chunk, &read, nullptr) || !read) {
            out.clear();
            return false;
        }
        offset += read;
    }
    return true;
}

inline bool Publish(const char* path, const void* data, size_t bytes)
{
    if (!path || !*path || (!data && bytes)) return false;
    const std::string dest(path);
    const size_t sep = dest.find_last_of("\\/");
    if (sep == dest.size()-1) return false;
    const std::string parent = sep == std::string::npos ? "." : dest.substr(0,sep+1);
    // Keep the root slash for drive and UNC roots.
    const std::string dir = parent.size()>1 && sep!=std::string::npos && dest[sep-1]!=':'
        ? parent.substr(0,parent.size()-1) : parent;
    if (!detail::EnsureDirectory(dir)) return false;
    static volatile LONG counter;
    char suffix[64];
    std::string temporary;
    HANDLE created = INVALID_HANDLE_VALUE;
    for (unsigned attempt=0; attempt<32; ++attempt) {
        std::snprintf(suffix,sizeof(suffix),"xr-cache-%08lx-%08lx-%08lx.tmp",
            GetCurrentProcessId(),GetTickCount(),static_cast<DWORD>(InterlockedIncrement(&counter)));
        temporary = (sep == std::string::npos ? std::string() : parent) + suffix;
        created = CreateFileA(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (created != INVALID_HANDLE_VALUE) break;
        if (GetLastError() != ERROR_FILE_EXISTS) return false;
    }
    detail::File file(created);
    if (!file.Valid()) return false;
    bool ok = true;
    const auto* p = static_cast<const unsigned char*>(data);
    while (bytes) {
        const DWORD chunk = static_cast<DWORD>(bytes > 0x100000u ? 0x100000u : bytes);
        DWORD written;
        if (!WriteFile(file.Get(), p, chunk, &written, nullptr) || !written) { ok=false; break; }
        p += written;
        bytes -= written;
    }
    if (ok) ok = FlushFileBuffers(file.Get()) != FALSE;
    if (!file.Close()) ok = false;
    if (ok) ok = MoveFileExA(temporary.c_str(), path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    if (!ok) DeleteFileA(temporary.c_str());
    return ok;
}
}
