#include "xrCore/xrCore.h"
#include "xr_3da/xrGame/saved_game_data.h"
#include <cstdio>
#include <vector>

namespace {
bool write_bytes(const char* file, const void* data, u32 size)
{
    FILE* out = fopen(file, "wb");
    if (!out) return false;
    const bool ok = fwrite(data, 1, size, out) == size;
    return fclose(out) == 0 && ok;
}

int exercise(const char* mode, const char* name)
{
    IReader* reader = FS.r_open("$game_saves$", name);
    if (!reader) { puts("rejected: cannot open VFS input"); return !strcmp(mode, "check") ? 2 : 3; }
    int result = 4;
    if (!strcmp(mode, "frozen-valid")) {
        // Only trusted, previously verified saves are passed to the frozen DLL.
        if (reader->elapsed() > 12 && reader->r_u32() == u32(-1) && reader->r_u32() >= 2) {
            const u32 size = reader->r_u32();
            std::vector<u8> output(size);
            if (size && rtc_decompress(output.data(), size, reader->pointer(), reader->elapsed()) == size &&
                write_bytes("payload.bin", output.data(), size)) result = 0;
        }
    } else if (!strcmp(mode, "pack")) {
        string_path dest;
        FS.update_path(dest, "$game_saves$", "packed.sav");
        u32 written;
        const char* error = SavedGameData::write(dest, reader->pointer(), reader->length(), written);
        if (error) puts(error);
        else if (written > 12) result = 0;
    } else if (!strcmp(mode, "codec")) {
        // The small destination fits highly repetitive input, but not every input.
        u8 input[1024] = {}, compressed[100] = {}, restored[1024] = {};
        result = 0;
        for (int i = 0; i != 2; ++i) {
            auto encode = i == 0 ? rtc_compress : rtc9_compress;
            auto decode = i == 0 ? rtc_decompress : rtc9_decompress;
            memset(compressed, 0x7d, sizeof(compressed));
            const u32 size = encode(compressed, sizeof(compressed), input, sizeof(input));
            if (!size || size > sizeof(compressed) || decode(restored, sizeof(restored), compressed, size) != sizeof(input) ||
                memcmp(restored, input, sizeof(input)) || decode(restored, sizeof(restored) - 1, compressed, size)) result = 4;
            memset(compressed, 0x7d, sizeof(compressed));
            if (encode(compressed, 1, input, sizeof(input))) result = 4;
            for (u8 byte : compressed) if (byte != 0x7d) result = 4;
        }
        if (rtc_csize(u32(-1)) || rtc9_csize(u32(-1))) result = 4;
    } else if (!strcmp(mode, "check")) {
        SavedGameData save;
        const char* error = save.decode(*reader);
        if (error) {
            printf("rejected: %s\n", error);
            result = save.size == 0 && !save.data && reader->tell() == 0 ? 2 : 4;
        } else if (reader->tell() == 0 && write_bytes("payload.bin", save.data, save.size)) {
            printf("stored=%d unpacked=%u\n", reader->length(), save.size);
            result = 0;
        }
    }
    FS.r_close(reader);
    return result;
}
}

int main(int argc, char** argv)
{
    if (argc != 3) return 1;
    Core._initialize("savecheck", nullptr, TRUE, "fsgame.ltx");
    const int result = exercise(argv[1], argv[2]);
    Core._destroy();
    return result;
}
