#include <cstdio>
#include <filesystem>
#include "xrCore/xrCore.h"
#include "xrCore/stream_reader.h"
#include "xr_3da/LevelFileChecks.h"
#define TRIVIAL_ENCRYPTOR_DECODER
#include "xr_3da/trivial_encryptor.h"

typedef void ArchiveDecoder(const void*, const u32&, void*);
extern XRCORE_API ArchiveDecoder* g_temporary_stuff;
namespace fs = std::filesystem;

// R2 reads these buffers from nested stream readers. Use only exported stream
// methods here so the frozen Win32 DLL owns the layout of its reader objects.
static bool compare_geometry_stream(const char* alias, const char* name, IReader& memory)
{
    CStreamReader* file = FS.rs_open(alias, name);
    if (!file) return false;
    bool ok = true;
    for (const u32 id : { fsL_HEADER, fsL_VB, fsL_IB, fsL_SWIS }) {
        const u32 length = memory.find_chunk(id);
        CStreamReader* child = file->open_chunk(id);
        if (!child || !length) ok = false;
        const u8* expected = static_cast<const u8*>(memory.pointer());
        u8 buffer[65537];
        for (u32 offset = 0; ok && offset < length;) {
            const u32 count = _min(u32(sizeof(buffer)), length - offset);
            child->r(buffer, count);
            ok = memcmp(buffer, expected + offset, count) == 0;
            offset += count;
        }
        if (child) FS.r_close(child);
        if (!ok) break;
        printf("stream %s %u %u\n", name, id, length);
    }
    FS.r_close(file);
    memory.rewind();
    return ok;
}

static bool extract(const char* alias, const char* name, const fs::path& output, FILE* manifest)
{
    const auto* entry = FS.exist(alias, name);
    if (!entry) return false;
    IReader* reader = FS.r_open(alias, name);
    if (!reader) return false;
    const auto length = reader->length();
    bool ok = length == entry->size_real;
    if (ok && !strcmp(name, "level")) {
        ok = level_file::level(*reader) == nullptr;
        reader->rewind();
    } else if (ok && !strcmp(name, "level.cform")) {
        hdrCFORM header;
        ok = level_file::cform(reader->pointer(), length, header) == nullptr;
    } else if (ok && !strcmp(name, "level.ai")) {
        ok = level_file::ai(reader->pointer(), length) == nullptr;
    } else if (ok && (!strcmp(name, "level.geom") || !strcmp(name, "level.geomx"))) {
        ok = compare_geometry_stream(alias, name, *reader);
    }
    if (ok) {
        const auto dest = output / name;
        std::error_code status;
        fs::create_directories(dest.parent_path(), status);
        FILE* file = status ? nullptr : fopen(dest.string().c_str(), "wb");
        if (file) {
            ok = fwrite(reader->pointer(), 1, length, file) == length;
            if (fclose(file)) ok = false;
        } else ok = false;
    }
    if (ok)
        fprintf(manifest, "%s\t%s\t%u\t%u\t%u\t%08x\n", alias, name, entry->vfs,
                entry->size_real, entry->size_compressed, entry->crc);
    FS.r_close(reader);
    if (!ok) fprintf(stderr, "Cannot export %s %s\n", alias, name);
    return ok;
}

static bool export_level(const fs::path& out)
{
    FILE* manifest = fopen((out / "entries.tsv").string().c_str(), "w");
    if (!manifest) return false;
    auto* names = FS.file_list_open("$level$", "", FS_ListFiles);
    bool ok = names && !names->empty();
    if (names) {
        for (const char* name : *names) {
            const fs::path rel(name);
            if (rel.is_absolute() || rel.has_root_name() || rel.lexically_normal() != rel ||
                !strncmp(name, "..", 2) || !extract("$level$", name, out / "level", manifest)) {
                ok = false;
                break;
            }
        }
        FS.file_list_close(names);
    }
    if (ok) ok = extract("$game_data$", "game.graph", out / "shared", manifest);
    if (ok) ok = extract("$game_spawn$", "all.spawn", out / "shared", manifest);
    return fclose(manifest) == 0 && ok;
}

static bool invalid_files()
{
    enum Format { Level, Cform, Ai };
    struct Case { const char* name; Format format; const char* message; };
    const Case checks[] = {
        {"short-header.level", Level, "Truncated level chunk table"},
        {"short-body.level", Level, "Truncated level chunk table"},
        {"wrong-version.level", Level, "Unsupported level version"},
        {"short-header.cform", Cform, "Truncated level.cform header"},
        {"short-body.cform", Cform, "Truncated level.cform geometry"},
        {"wrong-version.cform", Cform, "Unsupported level.cform version"},
        {"empty.cform", Cform, "Insufficient level.cform geometry"},
        {"three-vertices.cform", Cform, "Insufficient level.cform geometry"},
        {"one-triangle.cform", Cform, "Insufficient level.cform geometry"},
        {"bad-index.cform", Cform, "Invalid level.cform vertex index"},
        {"minimum.cform", Cform, nullptr},
        {"short-header.ai", Ai, "Truncated level.ai header"},
        {"short-body.ai", Ai, "Invalid level.ai node count"},
        {"wrong-version.ai", Ai, "Unsupported level.ai version"}
    };
    for (const auto& test : checks) {
        IReader* reader = FS.r_open("$fixtures$", test.name);
        if (!reader) return false;
        hdrCFORM header;
        const char* reason = nullptr;
        switch (test.format) {
            case Level: reason = level_file::level(*reader); break;
            case Cform: reason = level_file::cform(reader->pointer(), reader->length(), header); break;
            case Ai: reason = level_file::ai(reader->pointer(), reader->length()); break;
        }
        FS.r_close(reader);
        if (test.message ? !reason || strcmp(reason, test.message) : reason != nullptr) {
            fprintf(stderr, "%s: unexpected result: %s\n", test.name, reason ? reason : "accepted");
            return false;
        }
        printf("%s: %s\n", test.name, reason ? reason : "accepted");
    }
    return true;
}

int main(int argc, char** argv)
{
    if (argc != 3) return 1;
    setvbuf(stdout, nullptr, _IONBF, 0);
    g_temporary_stuff = &trivial_encryptor::decode;
    Core._initialize("cordoncheck", nullptr, TRUE, argv[1]);
    const bool ok = strcmp(argv[2], "--invalid") ? export_level(argv[2]) : invalid_files();
    Core._destroy();
    return ok ? 0 : 2;
}
